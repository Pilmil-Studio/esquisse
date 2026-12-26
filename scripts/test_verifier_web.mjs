import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import { createRequire } from 'node:module';

const require = createRequire(import.meta.url);
const verifierPath = path.resolve(import.meta.dirname, '../docs/verifier.js');
const V = require(verifierPath);
const enc = new TextEncoder();

function crc32(buf) {
  let c = 0xffffffff;
  for (let i = 0; i < buf.length; i++) {
    c ^= buf[i];
    for (let k = 0; k < 8; k++) c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) >>> 0 : (c >>> 1);
  }
  return (c ^ 0xffffffff) >>> 0;
}

function pngChunk(type, data) {
  const t = Buffer.from(type, 'ascii');
  const len = Buffer.alloc(4);
  len.writeUInt32BE(data.length, 0);
  const crcBuf = Buffer.alloc(4);
  crcBuf.writeUInt32BE(crc32(Buffer.concat([t, data])), 0);
  return Buffer.concat([len, t, data, crcBuf]);
}

function makePng(width, height, rgbaPixels, extraChunks = []) {
  const sig = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(width, 0);
  ihdr.writeUInt32BE(height, 4);
  ihdr[8] = 8; // bit depth
  ihdr[9] = 6; // RGBA
  const raw = Buffer.alloc(height * (1 + width * 4));
  for (let y = 0; y < height; y++) {
    raw[y * (1 + width * 4)] = 0;
    Buffer.from(rgbaPixels.buffer, rgbaPixels.byteOffset + y * width * 4, width * 4)
      .copy(raw, y * (1 + width * 4) + 1);
  }
  const idat = zlib.deflateSync(raw);
  return new Uint8Array(Buffer.concat([
    sig,
    pngChunk('IHDR', ihdr),
    pngChunk('IDAT', idat),
    ...extraChunks,
    pngChunk('IEND', Buffer.alloc(0)),
  ]));
}

function makeZipStore(entries) {
  const localParts = [];
  const cdParts = [];
  let offset = 0;
  for (const [name, dataU8] of Object.entries(entries)) {
    const nameBuf = Buffer.from(name, 'utf8');
    const data = Buffer.from(dataU8);
    const crc = crc32(data);
    const lh = Buffer.alloc(30);
    lh.writeUInt32LE(0x04034b50, 0);
    lh.writeUInt16LE(20, 4);
    lh.writeUInt16LE(0, 8); // STORE
    lh.writeUInt32LE(crc, 14);
    lh.writeUInt32LE(data.length, 18);
    lh.writeUInt32LE(data.length, 22);
    lh.writeUInt16LE(nameBuf.length, 26);
    localParts.push(lh, nameBuf, data);

    const ch = Buffer.alloc(46);
    ch.writeUInt32LE(0x02014b50, 0);
    ch.writeUInt16LE(20, 4);
    ch.writeUInt16LE(20, 6);
    ch.writeUInt16LE(0, 10);
    ch.writeUInt32LE(crc, 16);
    ch.writeUInt32LE(data.length, 20);
    ch.writeUInt32LE(data.length, 24);
    ch.writeUInt16LE(nameBuf.length, 28);
    ch.writeUInt32LE(offset, 42);
    cdParts.push(ch, nameBuf);

    offset += lh.length + nameBuf.length + data.length;
  }
  const cd = Buffer.concat(cdParts);
  const eocd = Buffer.alloc(22);
  eocd.writeUInt32LE(0x06054b50, 0);
  eocd.writeUInt16LE(Object.keys(entries).length, 8);
  eocd.writeUInt16LE(Object.keys(entries).length, 10);
  eocd.writeUInt32LE(cd.length, 12);
  eocd.writeUInt32LE(offset, 16);
  return new Uint8Array(Buffer.concat([...localParts, cd, eocd]));
}

function derTlv(tag, content) {
  const len = content.length;
  let lenBuf;
  if (len < 0x80) lenBuf = Buffer.from([len]);
  else if (len < 0x100) lenBuf = Buffer.from([0x81, len]);
  else lenBuf = Buffer.from([0x82, (len >> 8) & 0xff, len & 0xff]);
  return Buffer.concat([Buffer.from([tag]), lenBuf, content]);
}

function makeFakeTsr(digestBytes) {
  const sha256Oid = derTlv(0x06, Buffer.from([0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01]));
  const algId = derTlv(0x30, sha256Oid);
  const msgImprint = derTlv(0x30, Buffer.concat([algId, derTlv(0x04, Buffer.from(digestBytes))]));
  const tstInfo = derTlv(0x30, Buffer.concat([
    derTlv(0x02, Buffer.from([1])),
    derTlv(0x06, Buffer.from([0x2a, 0x01])),
    msgImprint,
    derTlv(0x02, Buffer.from([0x42])),
    derTlv(0x18, Buffer.from('20261225190000Z', 'ascii')),
  ]));
  const tstOid = derTlv(0x06, Buffer.from([0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x09, 0x10, 0x01, 0x04]));
  const signedDataOid = derTlv(0x06, Buffer.from([0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x07, 0x02]));
  const encapContentInfo = derTlv(0x30, Buffer.concat([tstOid, derTlv(0xa0, derTlv(0x04, tstInfo))]));
  const digestAlgs = derTlv(0x31, algId);
  const signedData = derTlv(0x30, Buffer.concat([derTlv(0x02, Buffer.from([3])), digestAlgs, encapContentInfo]));
  const contentInfo = derTlv(0x30, Buffer.concat([signedDataOid, derTlv(0xa0, signedData)]));
  const statusInfo = derTlv(0x30, derTlv(0x02, Buffer.from([0])));
  return new Uint8Array(derTlv(0x30, Buffer.concat([statusInfo, contentInfo])));
}

function makeFakeOts(digestBytes) {
  const magic = Buffer.from([
    0x00, 0x4f, 0x70, 0x65, 0x6e, 0x54, 0x69, 0x6d, 0x65, 0x73, 0x74, 0x61, 0x6d, 0x70, 0x73,
    0x00, 0x00, 0x50, 0x72, 0x6f, 0x6f, 0x66, 0x00,
    0xbf, 0x89, 0xe2, 0xe8, 0x84, 0xe8, 0x92, 0x94,
  ]);
  const pendingTrailer = Buffer.from([0x00, 0x83, 0xdf, 0xe3, 0x0d, 0x2e, 0xf9, 0x0c, 0x8e, 0x00]);
  return new Uint8Array(Buffer.concat([magic, Buffer.from([0x01, 0x08]), Buffer.from(digestBytes), pendingTrailer]));
}

async function generateKeyPair() {
  const kp = await globalThis.crypto.subtle.generateKey(
    { name: 'ECDSA', namedCurve: 'P-256' },
    true,
    ['sign', 'verify'],
  );
  const spki = new Uint8Array(await globalThis.crypto.subtle.exportKey('spki', kp.publicKey));
  const fp = await V.sha256Hex(spki);
  return { kp, spki, fp };
}

async function signManifest(kp, spki, fp, manifestObj, extraEnv = {}) {
  const manifestBytes = enc.encode(JSON.stringify(manifestObj));
  const sigInput = new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-PROOF-SIG-V1\0'), manifestBytes]));
  const sig = new Uint8Array(await globalThis.crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    kp.privateKey,
    sigInput,
  ));
  const proofDigest = await V.sha256Hex(new Uint8Array(Buffer.concat([manifestBytes, sig])));
  return {
    envelopeJson: JSON.stringify({
      envelope_version: 1,
      manifest_utf8_b64: V.base64UrlEncode(manifestBytes),
      manifest_sha256: await V.sha256Hex(manifestBytes),
      signature: {
        alg: 'ES256',
        sig_b64: V.base64UrlEncode(sig),
        public_key_spki_b64: V.base64UrlEncode(spki),
        key_fingerprint_sha256: fp,
        key_backing: 'tee',
        attestation_chain_pem: [],
      },
      proof_digest_sha256: proofDigest,
      ...extraEnv,
    }),
    proofDigestBytes: V.fromHex(proofDigest),
  };
}

function makePatternPixels(w, h) {
  const px = new Uint8Array(w * h * 4);
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      const o = (y * w + x) * 4;
      px[o] = (x * 7 + y * 3) & 0xff;
      px[o + 1] = ((x ^ y) * 5) & 0xff;
      px[o + 2] = (y * 9 + 40) & 0xff;
      px[o + 3] = 255;
    }
  }
  return px;
}

test('static audit: zero network, cookie, storage, or unsafe DOM sinks in verifier.js', () => {
  const src = fs.readFileSync(verifierPath, 'utf8');
  for (const forbidden of [
    'localStorage', 'sessionStorage', 'indexedDB', 'document.cookie',
    'XMLHttpRequest', 'sendBeacon', 'innerHTML', 'outerHTML', 'insertAdjacentHTML',
  ]) {
    assert.equal(src.includes(forbidden), false, `Forbidden API found: ${forbidden}`);
  }
  assert.equal(/\bfetch\s*\(/.test(src), false, 'fetch() must not appear');
});

test('PNG esQp + XMP: exact match, 1-px tamper, stripped copy + companion, perceptual match', async () => {
  const { kp, spki, fp } = await generateKeyPair();
  const px = makePatternPixels(48, 36);
  const barePng = makePng(48, 36, px);
  const bareInfo = await V.inspectPngBytes(barePng);

  const manifest = {
    schema: 'fr.pilmil.esquisse.proof.v1',
    document_id: '00000000-0000-4000-8000-000000000001',
    genesis_mode: 'blank',
    journal: { chain_head_sha256: 'a'.repeat(64) },
    render: {
      canvas_width: 48,
      canvas_height: 36,
      canonical_pixels_sha256: bareInfo.canonicalPixelsSha256,
      perceptual_hashes: {
        phash_64: bareInfo.perceptual.phash64,
        dhash_64: bareInfo.perceptual.dhash64,
        iscc_style_visual_id: bareInfo.perceptual.isccStyleVisualId,
      },
    },
    c2pa_aligned: {
      spec_reference: 'C2PA-v2.2-semantic',
      digital_source_type: 'http://cv.iptc.org/newscodes/digitalsourcetype/digitalArt',
    },
    artifact: { format: 'png', artifact_sha256: bareInfo.artifactSha256 },
    session_stats: { stroke_count: 12, input_integrity: { os_verified_event_count: 12 } },
  };
  const { envelopeJson, proofDigestBytes } = await signManifest(kp, spki, fp, manifest);
  const xmpPayload = Buffer.concat([
    Buffer.from('XML:com.adobe.xmp\0\0\0\0\0', 'ascii'),
    Buffer.from('<x:xmpmeta>digitalArt</x:xmpmeta>', 'utf8'),
  ]);
  const signedPng = makePng(48, 36, px, [
    pngChunk('esQp', Buffer.from(envelopeJson, 'utf8')),
    pngChunk('iTXt', xmpPayload),
  ]);

  const exactRes = await V.verifyBundle({ mainBytes: signedPng, expectedFingerprint: V.shortKeyIdFromFingerprint(fp) });
  assert.equal(exactRes.status, 'VERIFIED_EXACT');
  assert.equal(exactRes.checks.artifactMatch, true);
  assert.equal(exactRes.checks.pixelsMatch, true);
  assert.ok(exactRes.mainInfo.xmpText.includes('digitalArt'));

  const untrustedRes = await V.verifyBundle({ mainBytes: signedPng });
  assert.equal(untrustedRes.status, 'VERIFIED_UNTRUSTED_KEY');

  // 1-pixel tamper inside signed PNG -> TAMPERED_CONTENT
  const tamperedPx = px.slice();
  tamperedPx[0] ^= 0x01;
  const tamperedPng = makePng(48, 36, tamperedPx, [pngChunk('esQp', Buffer.from(envelopeJson, 'utf8'))]);
  const tamperedRes = await V.verifyBundle({ mainBytes: tamperedPng });
  assert.equal(tamperedRes.status, 'TAMPERED_CONTENT');

  // Copy with slight noise + companion .esqproof.json -> VERIFIED_PERCEPTUAL_COPY
  const copyPx = px.slice();
  for (let i = 0; i < copyPx.length; i += 4) {
    copyPx[i] = Math.min(255, copyPx[i] + 1);
  }
  const copyPng = makePng(48, 36, copyPx);
  const copyRes = await V.verifyBundle({ mainBytes: copyPng, companionBytes: enc.encode(envelopeJson) });
  assert.equal(copyRes.status, 'VERIFIED_PERCEPTUAL_COPY');
  assert.equal(copyRes.checks.perceptualMatch, true);

  // Receipts (.tsr and .ots)
  const goodTsr = makeFakeTsr(proofDigestBytes);
  assert.equal(V.inspectReceiptBytes(goodTsr, proofDigestBytes).valid, true);
  const badDigest = new Uint8Array(32).fill(0x55);
  assert.equal(V.inspectReceiptBytes(goodTsr, badDigest).valid, false);
  assert.equal(V.inspectReceiptBytes(goodTsr.subarray(0, 12), proofDigestBytes).valid, false);

  const goodOts = makeFakeOts(proofDigestBytes);
  assert.equal(V.inspectReceiptBytes(goodOts, proofDigestBytes).valid, true);
  assert.equal(V.inspectReceiptBytes(goodOts, badDigest).valid, false);

  // Revocation and rotation keycard checks
  const revPayload = enc.encode('revoke-2026');
  const revSig = new Uint8Array(await globalThis.crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-KEY-REVOKE-V1\0'), revPayload])),
  ));
  const revCard = JSON.stringify({
    artist_name: 'Artiste Test',
    public_key_spki_b64: V.base64UrlEncode(spki),
    key_fingerprint_sha256: fp,
    revocation: {
      payload_utf8_b64: V.base64UrlEncode(revPayload),
      sig_b64: V.base64UrlEncode(revSig),
    },
  });
  const revRes = await V.verifyBundle({ mainBytes: signedPng, keyCardText: revCard });
  assert.equal(revRes.status, 'KEY_REVOKED');

  const oldKey = await generateKeyPair();
  const rotPayload = enc.encode(`rotate:${fp}`);
  const rotSig = new Uint8Array(await globalThis.crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    oldKey.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-KEY-ROTATE-V1\0'), rotPayload])),
  ));
  const rotCard = JSON.stringify({
    artist_name: 'Artiste Test',
    public_key_spki_b64: V.base64UrlEncode(oldKey.spki),
    key_fingerprint_sha256: oldKey.fp,
    rotation: {
      new_public_key_spki_b64: V.base64UrlEncode(spki),
      payload_utf8_b64: V.base64UrlEncode(rotPayload),
      sig_b64: V.base64UrlEncode(rotSig),
    },
  });
  const rotRes = await V.verifyBundle({ mainBytes: signedPng, keyCardText: rotCard });
  assert.equal(rotRes.status, 'VERIFIED_EXACT');
  assert.equal(rotRes.trust.status, 'card_rotated');
});

test('ORA archive and .esqproof zip verification', async () => {
  const { kp, spki, fp } = await generateKeyPair();
  const px = makePatternPixels(32, 32);
  const mergedPng = makePng(32, 32, px);
  const mergedInfo = await V.inspectPngBytes(mergedPng);
  const baseEntries = {
    'mimetype': enc.encode('image/openraster'),
    'stack.xml': enc.encode('<image w="32" h="32"></image>'),
    'mergedimage.png': mergedPng,
  };
  const entriesMap = new Map(Object.entries(baseEntries));
  const oraHash = await V.computeOraEntriesSha256(entriesMap);
  const manifest = {
    schema: 'fr.pilmil.esquisse.proof.v1',
    document_id: '00000000-0000-4000-8000-000000000002',
    render: {
      canonical_pixels_sha256: mergedInfo.canonicalPixelsSha256,
      perceptual_hashes: { phash_64: mergedInfo.perceptual.phash64, dhash_64: mergedInfo.perceptual.dhash64 },
    },
    artifact: { format: 'ora', ora_entries_sha256: oraHash },
  };
  const { envelopeJson } = await signManifest(kp, spki, fp, manifest);
  const oraBytes = makeZipStore({ ...baseEntries, 'META-INF/esquisse-proof.json': enc.encode(envelopeJson) });
  const okOra = await V.verifyBundle({ mainBytes: oraBytes, expectedFingerprint: fp });
  assert.equal(okOra.status, 'VERIFIED_EXACT');
  assert.equal(okOra.checks.oraMatch, true);

  const badOra = makeZipStore({
    ...baseEntries,
    'stack.xml': enc.encode('<image w="32" h="32" tampered="1"></image>'),
    'META-INF/esquisse-proof.json': enc.encode(envelopeJson),
  });
  const badRes = await V.verifyBundle({ mainBytes: badOra });
  assert.equal(badRes.status, 'TAMPERED_CONTENT');
  assert.equal(badRes.checks.oraMatch, false);

  const esqProofZip = makeZipStore({
    'proof_envelope.json': enc.encode(envelopeJson),
    'journal.bin': new Uint8Array([1, 2, 3, 4]),
  });
  const proofRes = await V.verifyBundle({ mainBytes: esqProofZip });
  assert.equal(proofRes.status, 'VERIFIED_UNTRUSTED_KEY');
  assert.equal(proofRes.hasJournal, true);
});

test('PNG filters (Sub/Up/Average/Paeth), RGB8, DEFLATE ZIP, and malformed safety', async () => {
  const w = 16;
  const h = 16;
  const rgb = new Uint8Array(w * h * 3);
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      const o = (y * w + x) * 3;
      rgb[o] = (x * 15 + y * 5) & 0xff;
      rgb[o + 1] = (y * 13 + 7) & 0xff;
      rgb[o + 2] = ((x + y) * 11) & 0xff;
    }
  }
  const stride = w * 3;
  const paeth = (a, b, c) => {
    const p = a + b - c;
    const pa = Math.abs(p - a);
    const pb = Math.abs(p - b);
    const pc = Math.abs(p - c);
    return (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
  };
  const encodeWithFilter = (filterId) => {
    const raw = Buffer.alloc(h * (1 + stride));
    for (let y = 0; y < h; y++) {
      raw[y * (1 + stride)] = filterId;
      for (let x = 0; x < stride; x++) {
        const cur = rgb[y * stride + x];
        const left = x >= 3 ? rgb[y * stride + x - 3] : 0;
        const up = y > 0 ? rgb[(y - 1) * stride + x] : 0;
        const ul = y > 0 && x >= 3 ? rgb[(y - 1) * stride + x - 3] : 0;
        let encVal = cur;
        if (filterId === 1) encVal = (cur - left) & 0xff;
        else if (filterId === 2) encVal = (cur - up) & 0xff;
        else if (filterId === 3) encVal = (cur - ((left + up) >>> 1)) & 0xff;
        else if (filterId === 4) encVal = (cur - paeth(left, up, ul)) & 0xff;
        raw[y * (1 + stride) + 1 + x] = encVal;
      }
    }
    const sig = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
    const ihdr = Buffer.alloc(13);
    ihdr.writeUInt32BE(w, 0);
    ihdr.writeUInt32BE(h, 4);
    ihdr[8] = 8;
    ihdr[9] = 2; // RGB8
    return new Uint8Array(Buffer.concat([
      sig,
      pngChunk('IHDR', ihdr),
      pngChunk('IDAT', zlib.deflateSync(raw)),
      pngChunk('IEND', Buffer.alloc(0)),
    ]));
  };

  const baseline = await V.inspectPngBytes(encodeWithFilter(0));
  for (const f of [1, 2, 3, 4]) {
    const info = await V.inspectPngBytes(encodeWithFilter(f));
    assert.equal(info.canonicalPixelsSha256, baseline.canonicalPixelsSha256, `Filter ${f} canonical hash mismatch`);
    assert.equal(info.perceptual.phash64, baseline.perceptual.phash64, `Filter ${f} pHash mismatch`);
    assert.equal(info.perceptual.dhash64, baseline.perceptual.dhash64, `Filter ${f} dHash mismatch`);
  }

  // DEFLATE ZIP (method 8) + rejection of path traversal '..'
  const makeZipDeflate = (entries) => {
    const localParts = [];
    const cdParts = [];
    let offset = 0;
    for (const [name, dataU8] of Object.entries(entries)) {
      const nameBuf = Buffer.from(name, 'utf8');
      const data = Buffer.from(dataU8);
      const comp = zlib.deflateRawSync(data);
      const crc = crc32(data);
      const lh = Buffer.alloc(30);
      lh.writeUInt32LE(0x04034b50, 0);
      lh.writeUInt16LE(20, 4);
      lh.writeUInt16LE(8, 8); // DEFLATE
      lh.writeUInt32LE(crc, 14);
      lh.writeUInt32LE(comp.length, 18);
      lh.writeUInt32LE(data.length, 22);
      lh.writeUInt16LE(nameBuf.length, 26);
      localParts.push(lh, nameBuf, comp);

      const ch = Buffer.alloc(46);
      ch.writeUInt32LE(0x02014b50, 0);
      ch.writeUInt16LE(20, 4);
      ch.writeUInt16LE(20, 6);
      ch.writeUInt16LE(8, 10);
      ch.writeUInt32LE(crc, 16);
      ch.writeUInt32LE(comp.length, 20);
      ch.writeUInt32LE(data.length, 24);
      ch.writeUInt16LE(nameBuf.length, 28);
      ch.writeUInt32LE(offset, 42);
      cdParts.push(ch, nameBuf);
      offset += lh.length + nameBuf.length + comp.length;
    }
    const cd = Buffer.concat(cdParts);
    const eocd = Buffer.alloc(22);
    eocd.writeUInt32LE(0x06054b50, 0);
    eocd.writeUInt16LE(Object.keys(entries).length, 8);
    eocd.writeUInt16LE(Object.keys(entries).length, 10);
    eocd.writeUInt32LE(cd.length, 12);
    eocd.writeUInt32LE(offset, 16);
    return new Uint8Array(Buffer.concat([...localParts, cd, eocd]));
  };

  const z = makeZipDeflate({ 'hello.txt': enc.encode('bonjour esquisse '.repeat(10)) });
  const unzipped = await V.readZipEntries(z);
  assert.equal(new TextDecoder().decode(unzipped.get('hello.txt')), 'bonjour esquisse '.repeat(10));

  await assert.rejects(() => V.readZipEntries(makeZipDeflate({ '../evil.txt': enc.encode('x') })));
  await assert.rejects(() => V.inspectPngBytes(new Uint8Array([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0, 0])));
  assert.equal(V.inspectReceiptBytes(new Uint8Array([0x30, 0x82, 0x01]), new Uint8Array(32)).valid, false);
  assert.equal(V.inspectReceiptBytes(new Uint8Array([0x00, 0x4f, 0x70]), new Uint8Array(32)).valid, false);
  assert.equal((await V.verifyBundle({ mainBytes: encodeWithFilter(0) })).status, 'NO_PROOF_FOUND');
});

test('2-level Artist Identity certificate and post-loss device revocation', async () => {
  const master = await generateKeyPair();
  const device = await generateKeyPair();
  const px = makePatternPixels(32, 32);
  const barePng = makePng(32, 32, px);
  const bareInfo = await V.inspectPngBytes(barePng);

  const certPayload = enc.encode(JSON.stringify({
    master_fingerprint_sha256: master.fp,
    device_fingerprint_sha256: device.fp,
    issued_utc: '2026-12-25T20:00:00Z',
  }));
  const certSig = new Uint8Array(await globalThis.crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    master.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-DEVICE-CERT-V1\0'), certPayload])),
  ));
  const artistIdentity = {
    master_public_key_spki_b64: V.base64UrlEncode(master.spki),
    master_fingerprint_sha256: master.fp,
    master_short_id: V.shortKeyIdFromFingerprint(master.fp),
    device_seal_cert: {
      payload_utf8_b64: V.base64UrlEncode(certPayload),
      sig_b64: V.base64UrlEncode(certSig),
    },
  };
  const manifest = {
    schema: 'fr.pilmil.esquisse.proof.v1',
    document_id: '00000000-0000-4000-8000-000000000003',
    render: { canonical_pixels_sha256: bareInfo.canonicalPixelsSha256 },
    artifact: { format: 'png', artifact_sha256: bareInfo.artifactSha256 },
  };
  const manifestBytes = enc.encode(JSON.stringify(manifest));
  const sig = new Uint8Array(await globalThis.crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    device.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-PROOF-SIG-V1\0'), manifestBytes])),
  ));
  const envJson = JSON.stringify({
    envelope_version: 1,
    manifest_utf8_b64: V.base64UrlEncode(manifestBytes),
    manifest_sha256: await V.sha256Hex(manifestBytes),
    signature: {
      alg: 'ES256',
      sig_b64: V.base64UrlEncode(sig),
      public_key_spki_b64: V.base64UrlEncode(device.spki),
      key_fingerprint_sha256: device.fp,
      key_backing: 'tee',
      attestation_chain_pem: [],
      artist_identity: artistIdentity,
    },
    proof_digest_sha256: await V.sha256Hex(new Uint8Array(Buffer.concat([manifestBytes, sig]))),
  });
  const signedPng = makePng(32, 32, px, [pngChunk('esQp', Buffer.from(envJson, 'utf8'))]);

  // Confiance via l'identifiant court d'artiste (même si on ne connaît pas l'appareil)
  const okMaster = await V.verifyBundle({
    mainBytes: signedPng,
    expectedFingerprint: V.shortKeyIdFromFingerprint(master.fp),
  });
  assert.equal(okMaster.status, 'VERIFIED_EXACT');
  assert.equal(okMaster.trust.masterShortId, V.shortKeyIdFromFingerprint(master.fp));

  // Révocation post-perte du sceau d'appareil signée par la clé d'atelier
  const revPayload = enc.encode(`revoke:${device.fp}:2026-12-26T10:00:00Z:lost`);
  const revSig = new Uint8Array(await globalThis.crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    master.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-KEY-REVOKE-V1\0'), revPayload])),
  ));
  const masterCard = JSON.stringify({
    artist_name: 'Claire',
    public_key_spki_b64: V.base64UrlEncode(master.spki),
    key_fingerprint_sha256: master.fp,
    revoked_devices: [{
      payload_utf8_b64: V.base64UrlEncode(revPayload),
      sig_b64: V.base64UrlEncode(revSig),
    }],
  });
  const revRes = await V.verifyBundle({ mainBytes: signedPng, keyCardText: masterCard });
  assert.equal(revRes.status, 'KEY_REVOKED');

  // Un autre appareil révoqué dont le champ reason cite l'empreinte courante ne doit pas révoquer l'appareil courant.
  const otherDeviceFp = 'f'.repeat(64);
  const jsonRevOther = enc.encode(JSON.stringify({
    version: 1,
    master_fingerprint_sha256: master.fp,
    revoked_device_fingerprint_sha256: otherDeviceFp,
    reason: `replaced by ${device.fp}`,
    revoked_utc: '2026-12-26T10:05:00Z',
  }));
  const jsonRevOtherSig = new Uint8Array(await globalThis.crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    master.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-KEY-REVOKE-V1\0'), jsonRevOther])),
  ));
  const otherCard = JSON.stringify({
    artist_name: 'Claire',
    public_key_spki_b64: V.base64UrlEncode(master.spki),
    key_fingerprint_sha256: master.fp,
    revoked_devices: [{
      payload_utf8_b64: V.base64UrlEncode(jsonRevOther),
      sig_b64: V.base64UrlEncode(jsonRevOtherSig),
    }],
  });
  const notRevRes = await V.verifyBundle({ mainBytes: signedPng, keyCardText: otherCard });
  assert.equal(notRevRes.status, 'VERIFIED_EXACT');
});

test('ESQKEY1 QR payload parsing extracts artist name and enforces fingerprint match', async () => {
  const master = await generateKeyPair();
  const device = await generateKeyPair();
  const other = await generateKeyPair();
  const px = makePatternPixels(32, 32);
  const barePng = makePng(32, 32, px);
  const bareInfo = await V.inspectPngBytes(barePng);

  const certPayload = enc.encode(JSON.stringify({
    master_fingerprint_sha256: master.fp,
    device_fingerprint_sha256: device.fp,
    issued_utc: '2026-12-25T20:00:00Z',
  }));
  const certSig = new Uint8Array(await globalThis.crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    master.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-DEVICE-CERT-V1\0'), certPayload])),
  ));
  const manifest = {
    schema: 'fr.pilmil.esquisse.proof.v1',
    document_id: '00000000-0000-4000-8000-000000000004',
    render: { canonical_pixels_sha256: bareInfo.canonicalPixelsSha256 },
    artifact: { format: 'png', artifact_sha256: bareInfo.artifactSha256 },
  };
  const manifestBytes = enc.encode(JSON.stringify(manifest));
  const sig = new Uint8Array(await globalThis.crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    device.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-PROOF-SIG-V1\0'), manifestBytes])),
  ));
  const envJson = JSON.stringify({
    envelope_version: 1,
    manifest_utf8_b64: V.base64UrlEncode(manifestBytes),
    manifest_sha256: await V.sha256Hex(manifestBytes),
    signature: {
      alg: 'ES256',
      sig_b64: V.base64UrlEncode(sig),
      public_key_spki_b64: V.base64UrlEncode(device.spki),
      key_fingerprint_sha256: device.fp,
      key_backing: 'tee',
      attestation_chain_pem: [],
      artist_identity: {
        master_public_key_spki_b64: V.base64UrlEncode(master.spki),
        master_fingerprint_sha256: master.fp,
        master_short_id: V.shortKeyIdFromFingerprint(master.fp),
        device_seal_cert: {
          payload_utf8_b64: V.base64UrlEncode(certPayload),
          sig_b64: V.base64UrlEncode(certSig),
        },
      },
    },
    proof_digest_sha256: await V.sha256Hex(new Uint8Array(Buffer.concat([manifestBytes, sig]))),
  });
  const signedPng = makePng(32, 32, px, [pngChunk('esQp', Buffer.from(envJson, 'utf8'))]);

  const qrOk = `ESQKEY1|id=${V.shortKeyIdFromFingerprint(master.fp)}|fp=${master.fp}|name=Atelier%20L%C3%A9a`;
  const parsed = V.parseQrKeyPayload(qrOk);
  assert.deepEqual(parsed, {
    shortId: V.shortKeyIdFromFingerprint(master.fp),
    fingerprintSha256: master.fp,
    artistName: 'Atelier Léa',
  });
  const resOk = await V.verifyBundle({ mainBytes: signedPng, expectedFingerprint: qrOk });
  assert.equal(resOk.status, 'VERIFIED_EXACT');
  assert.equal(resOk.trust.artistLabel, 'Atelier Léa');

  const qrBad = `ESQKEY1|id=${V.shortKeyIdFromFingerprint(other.fp)}|fp=${other.fp}|name=Autre`;
  const resBad = await V.verifyBundle({ mainBytes: signedPng, expectedFingerprint: qrBad });
  assert.equal(resBad.status, 'TAMPERED_CONTENT');
  assert.equal(resBad.trust.matchesExpected, false);
  assert.equal(resBad.trust.artistLabel, null);

  assert.equal(V.parseQrKeyPayload(`ESQKEY1|id=ESQ-0000-0000-0000|fp=${master.fp}`), null);
  assert.equal(V.parseQrKeyPayload('ESQKEY1|fp=invalid'), null);
});

test('security regressions: rotation binding, perceptual mismatch, unbound content, invalid receipt, revoked override', async () => {
  const oldArtist = await generateKeyPair();
  const legitNew = await generateKeyPair();
  const attacker = await generateKeyPair();
  const px = makePatternPixels(32, 32);
  const barePng = makePng(32, 32, px);
  const bareInfo = await V.inspectPngBytes(barePng);

  // 1. Rotation signée légitime oldArtist -> legitNew, substituée avec attacker.spki
  const rotPayload = enc.encode(`rotate:${oldArtist.fp}:${legitNew.fp}:2026-12-26T00:00:00Z`);
  const rotSig = new Uint8Array(await globalThis.crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    oldArtist.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-KEY-ROTATE-V1\0'), rotPayload])),
  ));
  const attackerSignedPng = makePng(32, 32, px, [pngChunk('esQp', Buffer.from((await signManifest(attacker.kp, attacker.spki, attacker.fp, {
    schema: 'fr.pilmil.esquisse.proof.v1',
    document_id: '00000000-0000-4000-8000-000000000020',
    render: {
      canonical_pixels_sha256: bareInfo.canonicalPixelsSha256,
      perceptual_hashes: { phash_64: bareInfo.perceptual.phash64, dhash_64: bareInfo.perceptual.dhash64 },
    },
    artifact: { format: 'png', artifact_sha256: bareInfo.artifactSha256 },
  })).envelopeJson, 'utf8'))]);
  const forgedRotCard = JSON.stringify({
    artist_name: 'Alice',
    public_key_spki_b64: V.base64UrlEncode(oldArtist.spki),
    key_fingerprint_sha256: oldArtist.fp,
    rotation: {
      new_public_key_spki_b64: V.base64UrlEncode(attacker.spki),
      payload_utf8_b64: V.base64UrlEncode(rotPayload),
      sig_b64: V.base64UrlEncode(rotSig),
    },
  });
  assert.equal((await V.verifyBundle({ mainBytes: attackerSignedPng, keyCardText: forgedRotCard })).status, 'VERIFIED_UNTRUSTED_KEY');
  const legitSignedPng = makePng(32, 32, px, [pngChunk('esQp', Buffer.from((await signManifest(legitNew.kp, legitNew.spki, legitNew.fp, {
    schema: 'fr.pilmil.esquisse.proof.v1',
    document_id: '00000000-0000-4000-8000-000000000021',
    render: { canonical_pixels_sha256: bareInfo.canonicalPixelsSha256 },
    artifact: { format: 'png', artifact_sha256: bareInfo.artifactSha256 },
  })).envelopeJson, 'utf8'))]);
  const legitRotCard = JSON.stringify({
    artist_name: 'Alice',
    public_key_spki_b64: V.base64UrlEncode(oldArtist.spki),
    key_fingerprint_sha256: oldArtist.fp,
    rotation: {
      new_public_key_spki_b64: V.base64UrlEncode(legitNew.spki),
      payload_utf8_b64: V.base64UrlEncode(rotPayload),
      sig_b64: V.base64UrlEncode(rotSig),
    },
  });
  assert.equal((await V.verifyBundle({ mainBytes: legitSignedPng, keyCardText: legitRotCard })).status, 'VERIFIED_EXACT');

  // 2. Copie perceptuelle avec expectedFingerprint incompatible -> TAMPERED_CONTENT
  const companion = (await signManifest(legitNew.kp, legitNew.spki, legitNew.fp, {
    schema: 'fr.pilmil.esquisse.proof.v1',
    document_id: '00000000-0000-4000-8000-000000000022',
    render: {
      canonical_pixels_sha256: '0'.repeat(64),
      perceptual_hashes: { phash_64: bareInfo.perceptual.phash64, dhash_64: bareInfo.perceptual.dhash64 },
    },
    artifact: { format: 'png', artifact_sha256: '1'.repeat(64) },
  })).envelopeJson;
  const copyBadKey = await V.verifyBundle({
    mainBytes: barePng,
    companionBytes: enc.encode(companion),
    expectedFingerprint: attacker.fp,
  });
  assert.equal(copyBadKey.status, 'TAMPERED_CONTENT');

  // 3. Fichier binaire sans rapport + preuve ORA sans artifact_sha256 -> TAMPERED_CONTENT
  const oraOnlyProof = (await signManifest(legitNew.kp, legitNew.spki, legitNew.fp, {
    schema: 'fr.pilmil.esquisse.proof.v1',
    document_id: '00000000-0000-4000-8000-000000000023',
    render: { canonical_pixels_sha256: bareInfo.canonicalPixelsSha256 },
    artifact: { format: 'ora', ora_entries_sha256: 'a'.repeat(64) },
  })).envelopeJson;
  const unrelatedPdf = enc.encode('%PDF-1.4\nunrelated document');
  assert.equal((await V.verifyBundle({ mainBytes: unrelatedPdf, companionBytes: enc.encode(oraOnlyProof) })).status, 'TAMPERED_CONTENT');

  // 4. Reçu .tsr / .ots invalide -> verdict global INVALID_RECEIPT
  const badOts = makeFakeOts(new Uint8Array(32).fill(0x99));
  const withBadReceipt = await V.verifyBundle({
    mainBytes: legitSignedPng,
    expectedFingerprint: legitNew.fp,
    externalReceiptBytes: badOts,
  });
  assert.equal(withBadReceipt.status, 'INVALID_RECEIPT');

  // 5. Fiche revoked: true + bloc revocation mal signé -> reste KEY_REVOKED
  const badRevCard = JSON.stringify({
    artist_name: 'Alice',
    public_key_spki_b64: V.base64UrlEncode(legitNew.spki),
    key_fingerprint_sha256: legitNew.fp,
    revoked: true,
    revocation: {
      payload_utf8: `revoke:${legitNew.fp}:fake`,
      sig_b64: V.base64UrlEncode(new Uint8Array(64)),
    },
  });
  assert.equal((await V.verifyBundle({ mainBytes: legitSignedPng, keyCardText: badRevCard })).status, 'KEY_REVOKED');

  // 6. Ancienne clé révoquée + rotation valide -> ne doit PAS accorder card_rotated
  const oldRevRotPayload = enc.encode(`rotate:${oldArtist.fp}:${legitNew.fp}:2026-12-26T00:00:00Z`);
  const oldRevRotSig = new Uint8Array(await globalThis.crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    oldArtist.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-KEY-ROTATE-V1\0'), oldRevRotPayload])),
  ));
  const oldRevokePayload = enc.encode(`revoke:${oldArtist.fp}:compromised`);
  const oldRevokeSig = new Uint8Array(await globalThis.crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    oldArtist.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-KEY-REVOKE-V1\0'), oldRevokePayload])),
  ));
  const revokedWithRotCard = JSON.stringify({
    artist_name: 'Alice',
    public_key_spki_b64: V.base64UrlEncode(oldArtist.spki),
    key_fingerprint_sha256: oldArtist.fp,
    revoked: true,
    revocation: {
      payload_utf8_b64: V.base64UrlEncode(oldRevokePayload),
      sig_b64: V.base64UrlEncode(oldRevokeSig),
    },
    rotation: {
      new_public_key_spki_b64: V.base64UrlEncode(legitNew.spki),
      payload_utf8_b64: V.base64UrlEncode(oldRevRotPayload),
      sig_b64: V.base64UrlEncode(oldRevRotSig),
    },
  });
  const revRotRes = await V.verifyBundle({ mainBytes: legitSignedPng, keyCardText: revokedWithRotCard });
  assert.equal(revRotRes.status, 'VERIFIED_UNTRUSTED_KEY');
  assert.equal(revRotRes.trust.status, 'none');

  // 7. JSON principal sans rapport ({}) + preuve PNG valide séparée -> TAMPERED_CONTENT
  const legitPngCompanion = (await signManifest(legitNew.kp, legitNew.spki, legitNew.fp, {
    schema: 'fr.pilmil.esquisse.proof.v1',
    document_id: '00000000-0000-4000-8000-000000000024',
    render: { canonical_pixels_sha256: bareInfo.canonicalPixelsSha256 },
    artifact: { format: 'png', artifact_sha256: bareInfo.artifactSha256 },
  })).envelopeJson;
  const unrelatedJsonRes = await V.verifyBundle({
    mainBytes: enc.encode('{}'),
    mainName: 'unrelated.json',
    companionBytes: enc.encode(legitPngCompanion),
    expectedFingerprint: legitNew.fp,
  });
  assert.equal(unrelatedJsonRes.status, 'TAMPERED_CONTENT');

  // 8. Preuve seule (.esqproof.json et .esqproof ZIP) contenant artifact_sha256 -> VERIFIED_EXACT
  const standaloneJsonRes = await V.verifyBundle({
    mainBytes: enc.encode(legitPngCompanion),
    mainName: 'artwork.esqproof.json',
    expectedFingerprint: legitNew.fp,
  });
  assert.equal(standaloneJsonRes.status, 'VERIFIED_EXACT');
  assert.equal(standaloneJsonRes.checks.artifactMatch, null);
  const standaloneZipRes = await V.verifyBundle({
    mainBytes: makeZipStore({ 'proof_envelope.json': enc.encode(legitPngCompanion) }),
    mainName: 'artwork.esqproof',
    expectedFingerprint: legitNew.fp,
  });
  assert.equal(standaloneZipRes.status, 'VERIFIED_EXACT');
  assert.equal(standaloneZipRes.checks.artifactMatch, null);
});
