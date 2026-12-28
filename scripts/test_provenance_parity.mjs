// Test de parité croisée entre le vérificateur CLI C++ (esquisse_verify) et docs/verifier.js (WebCrypto).
// Usage : node scripts/test_provenance_parity.mjs --cli build/esquisse_verify
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import zlib from 'node:zlib';
import { createRequire } from 'node:module';

const require = createRequire(import.meta.url);
const V = require(path.resolve(import.meta.dirname, '../docs/verifier.js'));
const enc = new TextEncoder();

const cliIdx = process.argv.indexOf('--cli');
if (cliIdx < 0 || !process.argv[cliIdx + 1]) {
  console.error('Usage: node scripts/test_provenance_parity.mjs --cli <path-to-esquisse_verify>');
  process.exit(1);
}
const CLI = path.resolve(process.argv[cliIdx + 1]);
assert.ok(fs.existsSync(CLI), `CLI introuvable: ${CLI}`);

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
  const crc = Buffer.alloc(4);
  crc.writeUInt32BE(crc32(Buffer.concat([t, data])), 0);
  return Buffer.concat([len, t, data, crc]);
}

function makePng(w, h, rgba, extraChunks = []) {
  const sig = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(w, 0);
  ihdr.writeUInt32BE(h, 4);
  ihdr[8] = 8;
  ihdr[9] = 6;
  const raw = Buffer.alloc(h * (1 + w * 4));
  for (let y = 0; y < h; y++) {
    Buffer.from(rgba.buffer, rgba.byteOffset + y * w * 4, w * 4).copy(raw, y * (1 + w * 4) + 1);
  }
  return new Uint8Array(Buffer.concat([
    sig,
    pngChunk('IHDR', ihdr),
    pngChunk('IDAT', zlib.deflateSync(raw)),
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
    lh.writeUInt16LE(0, 8);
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
  const kp = await crypto.subtle.generateKey({ name: 'ECDSA', namedCurve: 'P-256' }, true, ['sign', 'verify']);
  const spki = new Uint8Array(await crypto.subtle.exportKey('spki', kp.publicKey));
  const fp = await V.sha256Hex(spki);
  return { kp, spki, fp };
}

function runCli(args) {
  const r = spawnSync(CLI, [...args, '--json'], { encoding: 'utf8' });
  assert.ok(r.stdout.trim().length > 0, `Sortie vide pour ${args.join(' ')} (stderr=${r.stderr})`);
  return { exitCode: r.status, json: JSON.parse(r.stdout.trim()) };
}

const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'esq_parity_'));
try {
  const master = await generateKeyPair();
  const device = await generateKeyPair();
  const other = await generateKeyPair();
  const w = 48;
  const h = 36;
  const px = new Uint8Array(w * h * 4);
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      const o = (y * w + x) * 4;
      px[o] = (x * 7 + y * 3) & 255;
      px[o + 1] = ((x ^ y) * 5) & 255;
      px[o + 2] = (y * 9 + 40) & 255;
      px[o + 3] = 255;
    }
  }
  const barePng = makePng(w, h, px);
  const bareInfo = await V.inspectPngBytes(barePng);
  const certPayload = enc.encode(JSON.stringify({
    version: 1,
    master_fingerprint_sha256: master.fp,
    device_fingerprint_sha256: device.fp,
    device_backing: 'tee',
    issued_utc: '2026-12-25T20:00:00Z',
  }));
  const certSig = new Uint8Array(await crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    master.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-DEVICE-CERT-V1\0'), certPayload])),
  ));
  const manifest = {
    schema: 'fr.pilmil.esquisse.proof.v1',
    document_id: '00000000-0000-4000-8000-000000000010',
    genesis_mode: 'blank',
    render: {
      canvas_width: w,
      canvas_height: h,
      canonical_pixels_sha256: bareInfo.canonicalPixelsSha256,
      perceptual_hashes: {
        phash_64: bareInfo.perceptual.phash64,
        dhash_64: bareInfo.perceptual.dhash64,
        iscc_style_visual_id: bareInfo.perceptual.isccStyleVisualId,
      },
    },
    artifact: { format: 'png', artifact_sha256: bareInfo.artifactSha256 },
  };
  const mBytes = enc.encode(JSON.stringify(manifest));
  const sig = new Uint8Array(await crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    device.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-PROOF-SIG-V1\0'), mBytes])),
  ));
  const envJson = JSON.stringify({
    envelope_version: 1,
    manifest_utf8_b64: V.base64UrlEncode(mBytes),
    manifest_sha256: await V.sha256Hex(mBytes),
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
    proof_digest_sha256: await V.sha256Hex(new Uint8Array(Buffer.concat([mBytes, sig]))),
  });

  const signedPng = makePng(w, h, px, [
    pngChunk('esQp', Buffer.from(envJson, 'utf8')),
    pngChunk('iTXt', Buffer.from('XML:com.adobe.xmp\0\0\0\0\0<x:xmpmeta>digitalArt</x:xmpmeta>', 'utf8')),
  ]);
  const signedPath = path.join(tmp, 'signed.png');
  fs.writeFileSync(signedPath, signedPng);

  const qrOk = `ESQKEY1|id=${V.shortKeyIdFromFingerprint(master.fp)}|fp=${master.fp}|name=Atelier%20L%C3%A9a`;
  const qrBad = `ESQKEY1|id=${V.shortKeyIdFromFingerprint(other.fp)}|fp=${other.fp}|name=Autre`;

  // 1. exact + nom d'artiste via QR ESQKEY1|...
  const jsExact = await V.verifyBundle({ mainBytes: signedPng, expectedFingerprint: qrOk });
  const cliExact = runCli([signedPath, '--expected', qrOk]);
  assert.equal(jsExact.status, 'VERIFIED_EXACT');
  assert.equal(cliExact.json.status, 'VERIFIED_EXACT');
  assert.equal(cliExact.exitCode, 0);
  assert.equal(jsExact.trust.artistLabel, 'Atelier Léa');
  assert.equal(cliExact.json.artist_name, 'Atelier Léa');
  assert.equal(cliExact.json.master_short_id, jsExact.trust.masterShortId);

  // 2. clé non confirmée
  const jsUntrusted = await V.verifyBundle({ mainBytes: signedPng });
  const cliUntrusted = runCli([signedPath]);
  assert.equal(jsUntrusted.status, 'VERIFIED_UNTRUSTED_KEY');
  assert.equal(cliUntrusted.json.status, 'VERIFIED_UNTRUSTED_KEY');
  assert.equal(cliUntrusted.exitCode, 2);

  // 3. empreinte QR différente
  const jsMismatch = await V.verifyBundle({ mainBytes: signedPng, expectedFingerprint: qrBad });
  const cliMismatch = runCli([signedPath, '--expected', qrBad]);
  assert.equal(jsMismatch.status, 'TAMPERED_CONTENT');
  assert.equal(cliMismatch.json.status, 'TAMPERED_CONTENT');
  assert.equal(cliMismatch.exitCode, 1);

  // 4. révocation post-perte signée par la clé d'atelier
  const revPayload = enc.encode(`revoke:${device.fp}:lost`);
  const revSig = new Uint8Array(await crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    master.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-KEY-REVOKE-V1\0'), revPayload])),
  ));
  const revCard = JSON.stringify({
    artist_name: 'Léa',
    public_key_spki_b64: V.base64UrlEncode(master.spki),
    key_fingerprint_sha256: master.fp,
    revoked_devices: [{ payload_utf8_b64: V.base64UrlEncode(revPayload), sig_b64: V.base64UrlEncode(revSig) }],
  });
  const revCardPath = path.join(tmp, 'revoked.esqkey.json');
  fs.writeFileSync(revCardPath, revCard);
  const jsRev = await V.verifyBundle({ mainBytes: signedPng, keyCardText: revCard });
  const cliRev = runCli([signedPath, '--key', revCardPath]);
  assert.equal(jsRev.status, 'KEY_REVOKED');
  assert.equal(cliRev.json.status, 'KEY_REVOKED');
  assert.equal(cliRev.exitCode, 1);

  // 4b. Un autre appareil révoqué dont le champ JSON reason cite l'empreinte courante ne doit pas révoquer celui-ci
  const otherDevFp = 'e'.repeat(64);
  const revOtherJson = enc.encode(JSON.stringify({
    version: 1,
    master_fingerprint_sha256: master.fp,
    revoked_device_fingerprint_sha256: otherDevFp,
    reason: `replaced by ${device.fp}`,
    revoked_utc: '2026-12-26T00:20:00Z',
  }));
  const revOtherSig = new Uint8Array(await crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    master.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-KEY-REVOKE-V1\0'), revOtherJson])),
  ));
  const revOtherCardPath = path.join(tmp, 'revoked_other.esqkey.json');
  const revOtherCard = JSON.stringify({
    artist_name: 'Léa',
    public_key_spki_b64: V.base64UrlEncode(master.spki),
    key_fingerprint_sha256: master.fp,
    revoked_devices: [{ payload_utf8_b64: V.base64UrlEncode(revOtherJson), sig_b64: V.base64UrlEncode(revOtherSig) }],
  });
  fs.writeFileSync(revOtherCardPath, revOtherCard);
  assert.equal((await V.verifyBundle({ mainBytes: signedPng, keyCardText: revOtherCard })).status, 'VERIFIED_EXACT');
  const cliNotRev = runCli([signedPath, '--key', revOtherCardPath]);
  assert.equal(cliNotRev.json.status, 'VERIFIED_EXACT');
  assert.equal(cliNotRev.exitCode, 0);

  // 4c. Rotation signée oldKey -> master substituée avec other.spki : rejetée des deux côtés
  const oldArtist = await generateKeyPair();
  const rotLegitPayload = enc.encode(`rotate:${oldArtist.fp}:${master.fp}:2026-12-26T00:00:00Z`);
  const rotLegitSig = new Uint8Array(await crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    oldArtist.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-KEY-ROTATE-V1\0'), rotLegitPayload])),
  ));
  const rotLegitCard = JSON.stringify({
    artist_name: 'Léa',
    public_key_spki_b64: V.base64UrlEncode(oldArtist.spki),
    key_fingerprint_sha256: oldArtist.fp,
    rotation: {
      new_public_key_spki_b64: V.base64UrlEncode(master.spki),
      payload_utf8_b64: V.base64UrlEncode(rotLegitPayload),
      sig_b64: V.base64UrlEncode(rotLegitSig),
    },
  });
  const rotLegitCardPath = path.join(tmp, 'rot_legit.esqkey.json');
  fs.writeFileSync(rotLegitCardPath, rotLegitCard);
  assert.equal((await V.verifyBundle({ mainBytes: signedPng, keyCardText: rotLegitCard })).status, 'VERIFIED_EXACT');
  const cliRotOk = runCli([signedPath, '--key', rotLegitCardPath]);
  assert.equal(cliRotOk.json.status, 'VERIFIED_EXACT');
  assert.equal(cliRotOk.exitCode, 0);

  const rotForgedPayload = enc.encode(`rotate:${oldArtist.fp}:${other.fp}:2026-12-26T00:00:00Z`);
  const rotForgedSig = new Uint8Array(await crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    oldArtist.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-KEY-ROTATE-V1\0'), rotForgedPayload])),
  ));
  const rotForgedCard = JSON.stringify({
    artist_name: 'Léa',
    public_key_spki_b64: V.base64UrlEncode(oldArtist.spki),
    key_fingerprint_sha256: oldArtist.fp,
    rotation: {
      new_public_key_spki_b64: V.base64UrlEncode(master.spki),
      payload_utf8_b64: V.base64UrlEncode(rotForgedPayload),
      sig_b64: V.base64UrlEncode(rotForgedSig),
    },
  });
  const rotForgedCardPath = path.join(tmp, 'rot_forged.esqkey.json');
  fs.writeFileSync(rotForgedCardPath, rotForgedCard);
  assert.equal((await V.verifyBundle({ mainBytes: signedPng, keyCardText: rotForgedCard })).status, 'VERIFIED_UNTRUSTED_KEY');
  const cliRotBad = runCli([signedPath, '--key', rotForgedCardPath]);
  assert.equal(cliRotBad.json.status, 'VERIFIED_UNTRUSTED_KEY');
  assert.equal(cliRotBad.exitCode, 2);

  // 5. PNG altéré d'un pixel
  const badPx = px.slice();
  badPx[0] ^= 1;
  const tamperedPng = makePng(w, h, badPx, [pngChunk('esQp', Buffer.from(envJson, 'utf8'))]);
  const tamperedPath = path.join(tmp, 'tampered.png');
  fs.writeFileSync(tamperedPath, tamperedPng);
  const jsBad = await V.verifyBundle({ mainBytes: tamperedPng });
  const cliBad = runCli([tamperedPath]);
  assert.equal(jsBad.status, 'TAMPERED_CONTENT');
  assert.equal(cliBad.json.status, 'TAMPERED_CONTENT');
  assert.equal(cliBad.exitCode, 1);

  // 6. ORA signé + archive altérée
  const mergedPng = makePng(w, h, px);
  const mergedInfo = await V.inspectPngBytes(mergedPng);
  const oraBase = {
    'mimetype': enc.encode('image/openraster'),
    'stack.xml': enc.encode(`<image w="${w}" h="${h}"></image>`),
    'mergedimage.png': mergedPng,
  };
  const oraHash = await V.computeOraEntriesSha256(new Map(Object.entries(oraBase)));
  const oraMan = enc.encode(JSON.stringify({
    schema: 'fr.pilmil.esquisse.proof.v1',
    document_id: '00000000-0000-4000-8000-000000000011',
    render: { canonical_pixels_sha256: mergedInfo.canonicalPixelsSha256 },
    artifact: { format: 'ora', ora_entries_sha256: oraHash },
  }));
  const oraSig = new Uint8Array(await crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    device.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-PROOF-SIG-V1\0'), oraMan])),
  ));
  const oraEnv = JSON.stringify({
    envelope_version: 1,
    manifest_utf8_b64: V.base64UrlEncode(oraMan),
    manifest_sha256: await V.sha256Hex(oraMan),
    signature: {
      alg: 'ES256',
      sig_b64: V.base64UrlEncode(oraSig),
      public_key_spki_b64: V.base64UrlEncode(device.spki),
      key_fingerprint_sha256: device.fp,
      key_backing: 'tee',
      attestation_chain_pem: [],
    },
    proof_digest_sha256: await V.sha256Hex(new Uint8Array(Buffer.concat([oraMan, oraSig]))),
  });
  const oraOk = makeZipStore({ ...oraBase, 'META-INF/esquisse-proof.json': enc.encode(oraEnv) });
  const oraOkPath = path.join(tmp, 'signed.ora');
  fs.writeFileSync(oraOkPath, oraOk);
  const jsOra = await V.verifyBundle({ mainBytes: oraOk, expectedFingerprint: device.fp });
  const cliOra = runCli([oraOkPath, '--expected', device.fp]);
  assert.equal(jsOra.status, 'VERIFIED_EXACT');
  assert.equal(cliOra.json.status, 'VERIFIED_EXACT');
  assert.equal(cliOra.exitCode, 0);

  // 7. Reçu RFC 3161 (.tsr) valide et invalide
  const pngProofDigest = V.fromHex(await V.sha256Hex(new Uint8Array(Buffer.concat([mBytes, sig]))));
  const badDigest = new Uint8Array(32).fill(0x5a);
  const tsrOkPath = path.join(tmp, 'ok.tsr');
  const tsrBadPath = path.join(tmp, 'bad.tsr');
  fs.writeFileSync(tsrOkPath, makeFakeTsr(pngProofDigest));
  fs.writeFileSync(tsrBadPath, makeFakeTsr(badDigest));
  assert.equal(runCli([signedPath, '--expected', qrOk, '--receipt', tsrOkPath]).exitCode, 0);
  assert.equal((await V.verifyBundle({ mainBytes: signedPng, expectedFingerprint: qrOk, externalReceiptBytes: makeFakeTsr(pngProofDigest) })).receipts[0].valid, true);
  assert.equal(runCli([signedPath, '--expected', qrOk, '--receipt', tsrBadPath]).json.status, 'INVALID_RECEIPT');
  assert.equal((await V.verifyBundle({ mainBytes: signedPng, expectedFingerprint: qrOk, externalReceiptBytes: makeFakeTsr(badDigest) })).receipts[0].valid, false);

  // 8. Preuve OpenTimestamps (.ots) valide et invalide
  const otsOkPath = path.join(tmp, 'ok.ots');
  const otsBadPath = path.join(tmp, 'bad.ots');
  fs.writeFileSync(otsOkPath, makeFakeOts(pngProofDigest));
  fs.writeFileSync(otsBadPath, makeFakeOts(badDigest));
  assert.equal(runCli([signedPath, '--expected', qrOk, '--receipt', otsOkPath]).exitCode, 0);
  assert.equal((await V.verifyBundle({ mainBytes: signedPng, expectedFingerprint: qrOk, externalReceiptBytes: makeFakeOts(pngProofDigest) })).receipts[0].valid, true);
  assert.equal(runCli([signedPath, '--expected', qrOk, '--receipt', otsBadPath]).json.status, 'INVALID_RECEIPT');
  assert.equal((await V.verifyBundle({ mainBytes: signedPng, expectedFingerprint: qrOk, externalReceiptBytes: makeFakeOts(badDigest) })).receipts[0].valid, false);

  // 9. ORA altérée (stack.xml modifié)
  const oraBad = makeZipStore({
    ...oraBase,
    'stack.xml': enc.encode(`<image w="${w}" h="${h}" x="1"></image>`),
    'META-INF/esquisse-proof.json': enc.encode(oraEnv),
  });
  const oraBadPath = path.join(tmp, 'tampered.ora');
  fs.writeFileSync(oraBadPath, oraBad);
  assert.equal((await V.verifyBundle({ mainBytes: oraBad, expectedFingerprint: device.fp })).status, 'TAMPERED_CONTENT');
  const cliOraBad = runCli([oraBadPath, '--expected', device.fp]);
  assert.equal(cliOraBad.json.status, 'TAMPERED_CONTENT');
  assert.equal(cliOraBad.exitCode, 1);

  // 10. Fichier binaire/PDF sans rapport + preuve PNG séparée -> TAMPERED_CONTENT
  const proofOnlyPath = path.join(tmp, 'companion.esqproof.json');
  fs.writeFileSync(proofOnlyPath, envJson);
  const unrelatedPdfBytes = enc.encode('%PDF-1.4\nunrelated document');
  const unrelatedPdfPath = path.join(tmp, 'unrelated.pdf');
  fs.writeFileSync(unrelatedPdfPath, unrelatedPdfBytes);
  const jsUnrelated = await V.verifyBundle({ mainBytes: unrelatedPdfBytes, companionBytes: enc.encode(envJson) });
  const cliUnrelated = runCli([unrelatedPdfPath, '--proof', proofOnlyPath]);
  assert.equal(jsUnrelated.status, 'TAMPERED_CONTENT');
  assert.equal(cliUnrelated.json.status, 'TAMPERED_CONTENT');
  assert.equal(cliUnrelated.exitCode, 1);

  // 11. Ancienne clé révoquée portant une rotation valide vers device -> ne doit PAS accorder card_rotated
  const rotOldPayload = enc.encode(`rotate:${other.fp}:${device.fp}:2026-12-26T00:00:00Z`);
  const rotOldSig = new Uint8Array(await crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    other.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-KEY-ROTATE-V1\0'), rotOldPayload])),
  ));
  const revOldPayload = enc.encode(`revoke:${other.fp}:compromised`);
  const revOldSig = new Uint8Array(await crypto.subtle.sign(
    { name: 'ECDSA', hash: 'SHA-256' },
    other.kp.privateKey,
    new Uint8Array(Buffer.concat([Buffer.from('ESQUISSE-KEY-REVOKE-V1\0'), revOldPayload])),
  ));
  const revokedRotCard = JSON.stringify({
    artist_name: 'Ancienne',
    public_key_spki_b64: V.base64UrlEncode(other.spki),
    key_fingerprint_sha256: other.fp,
    revoked: true,
    revocation: { payload_utf8_b64: V.base64UrlEncode(revOldPayload), sig_b64: V.base64UrlEncode(revOldSig) },
    rotation: {
      new_public_key_spki_b64: V.base64UrlEncode(device.spki),
      payload_utf8_b64: V.base64UrlEncode(rotOldPayload),
      sig_b64: V.base64UrlEncode(rotOldSig),
    },
  });
  const revokedRotCardPath = path.join(tmp, 'revoked_rot.esqkey.json');
  fs.writeFileSync(revokedRotCardPath, revokedRotCard);
  const jsRevRot = await V.verifyBundle({ mainBytes: signedPng, keyCardText: revokedRotCard });
  const cliRevRot = runCli([signedPath, '--key', revokedRotCardPath]);
  assert.equal(jsRevRot.status, 'VERIFIED_UNTRUSTED_KEY');
  assert.equal(cliRevRot.json.status, 'VERIFIED_UNTRUSTED_KEY');
  assert.equal(jsRevRot.trust.status, 'none');
  assert.equal(cliRevRot.exitCode, 2);

  // 12. Fichier JSON sans rapport ({}) + preuve PNG séparée -> TAMPERED_CONTENT
  const unrelatedJsonBytes = enc.encode('{}');
  const unrelatedJsonPath = path.join(tmp, 'unrelated.json');
  fs.writeFileSync(unrelatedJsonPath, unrelatedJsonBytes);
  const jsUnrelJson = await V.verifyBundle({
    mainBytes: unrelatedJsonBytes,
    mainName: 'unrelated.json',
    companionBytes: enc.encode(envJson),
    expectedFingerprint: qrOk,
  });
  const cliUnrelJson = runCli([unrelatedJsonPath, '--proof', proofOnlyPath, '--expected', qrOk]);
  assert.equal(jsUnrelJson.status, 'TAMPERED_CONTENT');
  assert.equal(cliUnrelJson.json.status, 'TAMPERED_CONTENT');
  assert.equal(cliUnrelJson.exitCode, 1);

  // 13. Paquet .esqproof ZIP principal + preuve PNG séparée -> TAMPERED_CONTENT
  const dummyZipBytes = makeZipStore({ 'proof_envelope.json': enc.encode(envJson) });
  const dummyZipPath = path.join(tmp, 'bundle.esqproof');
  fs.writeFileSync(dummyZipPath, dummyZipBytes);
  const jsZipComp = await V.verifyBundle({
    mainBytes: dummyZipBytes,
    mainName: 'bundle.esqproof',
    companionBytes: enc.encode(envJson),
    expectedFingerprint: qrOk,
  });
  const cliZipComp = runCli([dummyZipPath, '--proof', proofOnlyPath, '--expected', qrOk]);
  assert.equal(jsZipComp.status, 'TAMPERED_CONTENT');
  assert.equal(cliZipComp.json.status, 'TAMPERED_CONTENT');
  assert.equal(cliZipComp.exitCode, 1);

  // 14. Preuve seule (.esqproof.json et .esqproof ZIP) contenant artifact_sha256 -> VERIFIED_EXACT
  const jsAloneJson = await V.verifyBundle({
    mainBytes: enc.encode(envJson),
    mainName: 'companion.esqproof.json',
    expectedFingerprint: qrOk,
  });
  const cliAloneJson = runCli([proofOnlyPath, '--expected', qrOk]);
  assert.equal(jsAloneJson.status, 'VERIFIED_EXACT');
  assert.equal(cliAloneJson.json.status, 'VERIFIED_EXACT');
  assert.equal(cliAloneJson.exitCode, 0);

  const jsAloneZip = await V.verifyBundle({
    mainBytes: dummyZipBytes,
    mainName: 'bundle.esqproof',
    expectedFingerprint: qrOk,
  });
  const cliAloneZip = runCli([dummyZipPath, '--expected', qrOk]);
  assert.equal(jsAloneZip.status, 'VERIFIED_EXACT');
  assert.equal(cliAloneZip.json.status, 'VERIFIED_EXACT');
  assert.equal(cliAloneZip.exitCode, 0);

  console.log('PARITY OK: 14/14 scénarios C++ esquisse_verify ↔ JS WebCrypto verifier.js identiques');
} finally {
  fs.rmSync(tmp, { recursive: true, force: true });
}
