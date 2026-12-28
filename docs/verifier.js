(function (root) {
  'use strict';

  const DOMAIN_PIXELS = asciiBytes('ESQUISSE-PIXELS-V1\0');
  const DOMAIN_SIG = asciiBytes('ESQUISSE-PROOF-SIG-V1\0');
  const DOMAIN_REVOKE = asciiBytes('ESQUISSE-KEY-REVOKE-V1\0');
  const DOMAIN_ROTATE = asciiBytes('ESQUISSE-KEY-ROTATE-V1\0');
  const DOMAIN_DEVICE_CERT = asciiBytes('ESQUISSE-DEVICE-CERT-V1\0');
  const PNG_SIG = new Uint8Array([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
  const PNG_IEND = new Uint8Array([0, 0, 0, 0, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82]);
  const OTS_MAGIC = new Uint8Array([
    0x00, 0x4f, 0x70, 0x65, 0x6e, 0x54, 0x69, 0x6d, 0x65, 0x73, 0x74, 0x61, 0x6d, 0x70, 0x73,
    0x00, 0x00, 0x50, 0x72, 0x6f, 0x6f, 0x66, 0x00,
    0xbf, 0x89, 0xe2, 0xe8, 0x84, 0xe8, 0x92, 0x94,
  ]);
  const SHA256_OID = new Uint8Array([0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01]);
  const TSTINFO_OID = new Uint8Array([0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x09, 0x10, 0x01, 0x04]);
  const XMP_KEYWORD = 'XML:com.adobe.xmp';
  const CROCKFORD = '0123456789ABCDEFGHJKMNPQRSTVWXYZ';
  const MAX_PNG_DIM = 16384;
  const MAX_PNG_RAW_BYTES = 256 * 1024 * 1024;
  const MAX_ZIP_ENTRY_BYTES = 64 * 1024 * 1024;
  const MAX_ZIP_TOTAL_BYTES = 128 * 1024 * 1024;
  const MAX_ZIP_ENTRIES = 4096;
  const DEFAULT_PHASH_MAX_DIST = 8;
  const DEFAULT_DHASH_MAX_DIST = 10;

  const CRC_TABLE = (function () {
    const t = new Uint32Array(256);
    for (let n = 0; n < 256; n++) {
      let c = n;
      for (let k = 0; k < 8; k++) {
        c = (c & 1) !== 0 ? (0xedb88320 ^ (c >>> 1)) >>> 0 : c >>> 1;
      }
      t[n] = c >>> 0;
    }
    return t;
  })();

  const COS_TABLE = (function () {
    const table = new Float64Array(8 * 32);
    for (let u = 0; u < 8; u++) {
      for (let x = 0; x < 32; x++) {
        table[u * 32 + x] = Math.cos((Math.PI * (2 * x + 1) * u) / 64.0);
      }
    }
    return table;
  })();

  const TEXT_ENC = new TextEncoder();
  const TEXT_DEC = new TextDecoder('utf-8', { fatal: false });
  const TEXT_DEC_STRICT = new TextDecoder('utf-8', { fatal: true });

  const I18N = {
    fr: {
      skip: 'Aller au contenu',
      nav_sources: 'Sources',
      nav_privacy: 'Confidentialité',
      nav_code: 'Code source',
      title: 'Vérifier une œuvre Esquisse',
      lead: "Contrôlez la signature cryptographique, les empreintes de pixels ou visuelles, la fiche de clé de l'artiste et les éventuels reçus d'horodatage directement dans votre navigateur.",
      privacy_strong: 'Traitement 100 % local, zéro stockage.',
      privacy_body: "Aucun fichier n'est envoyé, aucun cookie, aucun stockage local et aucune requête réseau (CSP connect-src 'none'). Vous pouvez couper votre connexion avant d'ouvrir vos fichiers.",
      card_main: '1. Image ou paquet de preuve',
      drop_main_title: 'Choisir ou déposer le fichier principal',
      drop_main_hint: 'PNG signé (esQp), archive OpenRaster (.ora), paquet .esqproof, preuve .esqproof.json ou copie JPEG/WebP/PDF.',
      label_companion: 'Preuve séparée (.esqproof ou .esqproof.json, optionnel)',
      hint_companion: 'Utile pour vérifier une copie recompressée (JPEG/WebP), un PDF ou un PNG dont les métadonnées ont été retirées.',
      card_trust: "2. Clé d'artiste et horodatage (optionnel)",
      label_keyfile: 'Fiche de clé publique (.esqkey.json ou esquisse-keys.json)',
      hint_keyfile: "Permet de vérifier l'identité déclarée, une rotation signée ou une révocation.",
      label_fp: 'Empreinte, ID court ou QR d’artiste (ESQ-…, SHA-256 ou ESQKEY1|…)',
      label_receipt: "Reçu d'horodatage externe (.tsr ou .ots, optionnel)",
      btn_verify: 'Vérifier localement',
      btn_clear: 'Effacer de la mémoire',
      limits_title: 'Ce que cette vérification prouve — et ses limites',
      page_title: 'Vérifier une œuvre Esquisse · local et sans stockage',
      limit_1_lbl: 'Prouvé :',
      limit_1_body: "la signature ECDSA P-256 (ES256) sur le manifeste exact, l'intégrité des pixels canoniques (ou la correspondance visuelle pHash/dHash pour une copie recompressée), la cohérence des entrées ORA, et l'empreinte contenue dans un reçu .tsr ou .ots.",
      limit_2_lbl: 'Non prouvé hors ligne :',
      limit_2_body: "ce vérificateur ne peut pas empêcher une compromission complète du système d'exploitation (root, injection uinput, émulateur ou APK modifié). Il n'a pas valeur de certification « garanti sans IA ».",
      limit_3_lbl: 'Horloge :',
      limit_3_body: "les dates déclarées dans le manifeste proviennent de l'appareil ; seul un reçu d'horodatage externe vérifié (.tsr / .ots) apporte une borne temporelle indépendante.",
      limit_4_lbl: 'Niveau 2 (rejeu complet) :',
      limit_4_body: "le navigateur réalise le Niveau 1 sans rien télécharger. Pour rejouer intégralement journal.bin en pixels, utilisez l'application Esquisse ou l'outil en ligne de commande",
      foot_contact: 'Contact :',
      foot_license: 'Licence MPL-2.0',
      foot_pilmil_ver: 'Vérificateur sur pilmil.org',
      foot_made: 'Une application Pilmil Studio',
      foot_apps: 'Découvrir toutes nos applications hors ligne →',
      no_file: 'Sélectionnez ou déposez au moins un fichier à vérifier.',
      s_exact: 'Preuve cryptographique valide (correspondance exacte)',
      s_exact_desc: 'La signature ECDSA P-256 et les empreintes exactes du fichier ou des pixels correspondent.',
      s_perceptual: 'Copie visuelle reconnue (recompression ou redimensionnement)',
      s_perceptual_desc: "La signature du paquet de preuve est valide, mais le fichier image diffère octet par octet. Les empreintes perceptuelles pHash/dHash correspondent sous les seuils retenus. Cela ne remplace pas la vérification exacte de l'original.",
      s_untrusted: 'Signature valide — clé non confirmée',
      s_untrusted_desc: "La preuve est mathématiquement valide, mais la clé publique n'a pas encore été comparée à une fiche ou une empreinte attendue.",
      s_revoked: 'Clé révoquée par son propriétaire',
      s_revoked_desc: "La signature est techniquement correcte, mais la fiche de clé signale une révocation pour cette clé publique.",
      s_invalid_sig: 'Signature invalide',
      s_invalid_sig_desc: "La signature ECDSA P-256 ne correspond pas aux octets du manifeste ou la clé publique est incohérente.",
      s_invalid_receipt: "Reçu d'horodatage invalide",
      s_invalid_receipt_desc: "Un reçu .tsr ou .ots embarqué ou fourni est malformé ou ne correspond pas à l'empreinte de cette preuve.",
      s_tampered: 'Contenu altéré ou incohérent',
      s_tampered_desc: 'Les empreintes recalculées ne correspondent pas à celles scellées dans le manifeste signé.',
      s_no_proof: 'Aucune preuve Esquisse détectée',
      s_no_proof_desc: "Ce fichier ne contient ni chunk PNG esQp ni preuve OpenRaster, et aucune preuve séparée n'a été fournie.",
      s_invalid_fmt: 'Format non valide ou corrompu',
      s_invalid_fmt_desc: 'Le fichier soumis est tronqué, malformé ou dépasse les limites de sécurité.',
      sec_crypto: 'Contrôles cryptographiques',
      sec_key: 'Clé de signature et confiance',
      sec_session: 'Session, intégrité d’entrée et cinématique',
      sec_c2pa: 'Alignement C2PA v2.2 / IPTC / Soft-Binding',
      sec_timestamps: 'Horodatage et reçus externes',
      sec_replay: 'Rejeu déterministe (Niveau 2)',
      sec_preview: 'Aperçu local',
      k_status: 'Statut',
      k_format: 'Format',
      k_doc_id: 'Identifiant du document',
      k_genesis: 'Origine',
      k_artifact: 'Empreinte fichier (artifact_sha256)',
      k_pixels: 'Empreinte pixels (canonical_pixels_sha256)',
      k_ora: 'Empreinte entrées ORA',
      k_sig: 'Signature ECDSA P-256',
      k_chain: 'Tête de chaîne du journal',
      k_phash: 'Distance pHash / dHash',
      k_soft_binding: 'Identifiant visuel (Soft-Binding)',
      k_short_id: 'Identifiant court',
      k_artist_id: 'Signature d’artiste (identité)',
      k_device_seal: 'Sceau d’appareil',
      k_fp: 'Empreinte clé (SHA-256 SPKI)',
      k_backing: 'Stockage clé déclaré',
      k_trust: 'Correspondance de confiance',
      k_attestation: 'Attestation matérielle',
      k_xmp: 'Métadonnées XMP (iTXt)',
      k_strokes: 'Traits (annulés)',
      k_samples: 'Échantillons (pression mat. / inclinaison)',
      k_duration: 'Durée active de tracé',
      k_integrity: 'Intégrité d’entrée OS',
      k_integrity_note: 'Informatif uniquement (Android API 30+) : ne bloque jamais les utilisateurs d’outils d’accessibilité.',
      k_kinematics: 'Cinématique agrégée',
      k_disclosures: 'Mentions de provenance',
      k_created: 'Création (horloge appareil, déclarative)',
      k_sealed: 'Scellement (horloge appareil, déclarative)',
      k_receipts: 'Reçus externes',
      k_replay_cmd: 'Commande CLI pour rejeu complet',
      ok_word: 'OK',
      warn_word: 'À vérifier',
      err_word: 'Échec',
      absent_word: 'Absent',
      present_word: 'Présent',
      yes_word: 'Oui',
      no_word: 'Non',
      trust_match: 'Correspond à l’empreinte attendue',
      trust_mismatch: 'NE correspond PAS à l’empreinte attendue',
      trust_card_ok: 'Reconnue via fiche de clé',
      trust_card_rotated: 'Clé reliée par rotation signée',
      trust_card_revoked: 'Clé révoquée',
      trust_none: 'Aucune référence fournie',
      file_selected: 'Fichier sélectionné',
      bytes_unit: 'octets',
      error_prefix: 'Erreur',
    },
    en: {
      skip: 'Skip to content',
      nav_sources: 'Sources',
      nav_privacy: 'Privacy',
      nav_code: 'Source code',
      title: 'Verify an Esquisse artwork',
      lead: 'Check the cryptographic signature, canonical pixel or perceptual hashes, artist key card, and optional timestamp receipts directly inside your browser.',
      privacy_strong: '100% local processing, zero storage.',
      privacy_body: "No file is uploaded, no cookie, no local storage, and no network request (CSP connect-src 'none'). You can disconnect from the internet before opening your files.",
      card_main: '1. Image or proof package',
      drop_main_title: 'Choose or drop the main file',
      drop_main_hint: 'Signed PNG (esQp), OpenRaster (.ora), .esqproof bundle, .esqproof.json envelope, or JPEG/WebP/PDF copy.',
      label_companion: 'Separate proof (.esqproof or .esqproof.json, optional)',
      hint_companion: 'Useful when checking a recompressed copy (JPEG/WebP), a PDF, or a PNG stripped of metadata.',
      card_trust: '2. Artist key and timestamp (optional)',
      label_keyfile: 'Public key card (.esqkey.json or esquisse-keys.json)',
      hint_keyfile: 'Lets you verify the declared identity, signed key rotation, or revocation.',
      label_fp: 'Expected fingerprint, short ID, or artist QR (ESQ-…, SHA-256, or ESQKEY1|…)',
      label_receipt: 'External timestamp receipt (.tsr or .ots, optional)',
      btn_verify: 'Verify locally',
      btn_clear: 'Clear from memory',
      limits_title: 'What this check proves — and its limits',
      page_title: 'Verify an Esquisse artwork · local and zero storage',
      limit_1_lbl: 'Proved:',
      limit_1_body: 'the ECDSA P-256 (ES256) signature over the exact manifest bytes, canonical pixel integrity (or perceptual pHash/dHash match for a recompressed copy), ORA archive entry consistency, and the digest embedded in a .tsr or .ots receipt.',
      limit_2_lbl: 'Not proved offline:',
      limit_2_body: 'this verifier cannot stop full operating-system compromise (root, uinput injection, emulator, or modified APK). It is not a “guaranteed AI-free” certification.',
      limit_3_lbl: 'Clock:',
      limit_3_body: 'dates declared in the manifest come from the device; only a verified external timestamp receipt (.tsr / .ots) provides an independent time bound.',
      limit_4_lbl: 'Level 2 (full replay):',
      limit_4_body: 'the browser runs Level 1 with zero downloads. To deterministically replay journal.bin into pixels, use the Esquisse app or the command-line tool',
      foot_contact: 'Contact:',
      foot_license: 'MPL-2.0 licence',
      foot_pilmil_ver: 'Verifier on pilmil.org',
      foot_made: 'A Pilmil Studio app',
      foot_apps: 'Explore all our offline apps →',
      no_file: 'Select or drop at least one file to verify.',
      s_exact: 'Valid cryptographic proof (exact match)',
      s_exact_desc: 'The ECDSA P-256 signature and the exact file or pixel digests match.',
      s_perceptual: 'Visual copy matched (recompressed or resized)',
      s_perceptual_desc: 'The proof bundle signature is valid, while the image file differs byte-for-byte. Perceptual pHash/dHash values match within threshold. This does not replace verifying the original file.',
      s_untrusted: 'Valid signature — unconfirmed key',
      s_untrusted_desc: 'The proof is mathematically valid, but the public key has not been matched against a key card or expected fingerprint yet.',
      s_revoked: 'Key revoked by its owner',
      s_revoked_desc: 'The signature is technically valid, but the key card reports this public key as revoked.',
      s_invalid_sig: 'Invalid signature',
      s_invalid_sig_desc: 'The ECDSA P-256 signature does not match the manifest bytes or the public key is inconsistent.',
      s_invalid_receipt: 'Invalid timestamp receipt',
      s_invalid_receipt_desc: 'An embedded or supplied .tsr or .ots receipt is malformed or does not match this proof digest.',
      s_tampered: 'Tampered or mismatched content',
      s_tampered_desc: 'Recomputed hashes do not match the digests sealed inside the signed manifest.',
      s_no_proof: 'No Esquisse proof found',
      s_no_proof_desc: 'This file contains neither a PNG esQp chunk nor OpenRaster proof data, and no separate proof was provided.',
      s_invalid_fmt: 'Invalid or corrupted format',
      s_invalid_fmt_desc: 'The submitted file is truncated, malformed, or exceeds safety limits.',
      sec_crypto: 'Cryptographic checks',
      sec_key: 'Signing key and trust',
      sec_session: 'Session, input integrity and kinematics',
      sec_c2pa: 'C2PA v2.2 / IPTC / Soft-Binding alignment',
      sec_timestamps: 'Timestamps and external receipts',
      sec_replay: 'Deterministic replay (Level 2)',
      sec_preview: 'Local preview',
      k_status: 'Status',
      k_format: 'Format',
      k_doc_id: 'Document ID',
      k_genesis: 'Origin',
      k_artifact: 'File digest (artifact_sha256)',
      k_pixels: 'Pixel digest (canonical_pixels_sha256)',
      k_ora: 'ORA entries digest',
      k_sig: 'ECDSA P-256 signature',
      k_chain: 'Journal chain head',
      k_phash: 'pHash / dHash distance',
      k_soft_binding: 'Visual ID (Soft-Binding)',
      k_short_id: 'Short ID',
      k_artist_id: 'Artist signature (identity)',
      k_device_seal: 'Device seal',
      k_fp: 'Key fingerprint (SHA-256 SPKI)',
      k_backing: 'Declared key backing',
      k_trust: 'Trust match',
      k_attestation: 'Hardware attestation',
      k_xmp: 'XMP metadata (iTXt)',
      k_strokes: 'Strokes (cancelled)',
      k_samples: 'Samples (hw pressure / tilt)',
      k_duration: 'Active draw duration',
      k_integrity: 'OS input integrity',
      k_integrity_note: 'Informational only (Android API 30+): never blocks accessibility users.',
      k_kinematics: 'Aggregate kinematics',
      k_disclosures: 'Provenance disclosures',
      k_created: 'Created (device clock, declarative)',
      k_sealed: 'Sealed (device clock, declarative)',
      k_receipts: 'External receipts',
      k_replay_cmd: 'CLI command for full replay',
      ok_word: 'OK',
      warn_word: 'Review',
      err_word: 'Fail',
      absent_word: 'Absent',
      present_word: 'Present',
      yes_word: 'Yes',
      no_word: 'No',
      trust_match: 'Matches expected fingerprint',
      trust_mismatch: 'Does NOT match expected fingerprint',
      trust_card_ok: 'Recognized via key card',
      trust_card_rotated: 'Linked via signed key rotation',
      trust_card_revoked: 'Key revoked',
      trust_none: 'No reference provided',
      file_selected: 'Selected file',
      bytes_unit: 'bytes',
      error_prefix: 'Error',
    },
  };

  function asciiBytes(str) {
    const out = new Uint8Array(str.length);
    for (let i = 0; i < str.length; i++) out[i] = str.charCodeAt(i) & 0xff;
    return out;
  }

  function concatBytes(parts) {
    let total = 0;
    for (const p of parts) total += p.length;
    const out = new Uint8Array(total);
    let offset = 0;
    for (const p of parts) {
      out.set(p, offset);
      offset += p.length;
    }
    return out;
  }

  function bytesEqual(a, b) {
    if (!a || !b || a.length !== b.length) return false;
    let diff = 0;
    for (let i = 0; i < a.length; i++) diff |= a[i] ^ b[i];
    return diff === 0;
  }

  function toHex(bytes) {
    const hex = '0123456789abcdef';
    let out = '';
    for (let i = 0; i < bytes.length; i++) {
      const v = bytes[i];
      out += hex[(v >>> 4) & 0x0f] + hex[v & 0x0f];
    }
    return out;
  }

  function fromHex(hex) {
    if (typeof hex !== 'string') return null;
    const clean = hex.trim();
    if (clean.length % 2 !== 0 || !/^[0-9a-fA-F]*$/.test(clean)) return null;
    const out = new Uint8Array(clean.length / 2);
    for (let i = 0; i < out.length; i++) {
      out[i] = parseInt(clean.slice(i * 2, i * 2 + 2), 16);
    }
    return out;
  }

  function base64UrlDecode(str) {
    if (typeof str !== 'string') return null;
    const s = str.trim();
    if (s.length === 0) return new Uint8Array(0);
    if (!/^[A-Za-z0-9\-_]+$/.test(s)) return null;
    const rem = s.length % 4;
    if (rem === 1) return null;
    const padded = s.replace(/-/g, '+').replace(/_/g, '/') + (rem === 0 ? '' : '='.repeat(4 - rem));
    try {
      const bin = atob(padded);
      const out = new Uint8Array(bin.length);
      for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
      return out;
    } catch (_) {
      return null;
    }
  }

  function base64UrlEncode(bytes) {
    let bin = '';
    for (let i = 0; i < bytes.length; i++) bin += String.fromCharCode(bytes[i]);
    return btoa(bin).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/, '');
  }

  function readU32Be(bytes, off) {
    return (((bytes[off] << 24) >>> 0) | (bytes[off + 1] << 16) | (bytes[off + 2] << 8) | bytes[off + 3]) >>> 0;
  }

  function readU32Le(bytes, off) {
    return (bytes[off] | (bytes[off + 1] << 8) | (bytes[off + 2] << 16) | ((bytes[off + 3] << 24) >>> 0)) >>> 0;
  }

  function readU16Le(bytes, off) {
    return (bytes[off] | (bytes[off + 1] << 8)) >>> 0;
  }

  function u32LeBytes(v) {
    return new Uint8Array([v & 0xff, (v >>> 8) & 0xff, (v >>> 16) & 0xff, (v >>> 24) & 0xff]);
  }

  function crc32(bytes, start = 0, len = bytes.length - start) {
    let crc = 0xffffffff;
    const end = start + len;
    for (let i = start; i < end; i++) {
      crc = CRC_TABLE[(crc ^ bytes[i]) & 0xff] ^ (crc >>> 8);
    }
    return (crc ^ 0xffffffff) >>> 0;
  }

  async function sha256(bytes) {
    const buf = await root.crypto.subtle.digest('SHA-256', bytes);
    return new Uint8Array(buf);
  }

  async function sha256Hex(bytes) {
    return toHex(await sha256(bytes));
  }

  function shortKeyIdFromFingerprint(sha256HexStr) {
    const bytes = fromHex(sha256HexStr);
    if (!bytes || bytes.length !== 32) return null;
    let symbols = '';
    let bitBuf = 0;
    let bitsInBuf = 0;
    let idx = 0;
    for (let i = 0; i < 12; i++) {
      while (bitsInBuf < 5) {
        bitBuf = (bitBuf << 8) | bytes[idx++];
        bitsInBuf += 8;
      }
      bitsInBuf -= 5;
      symbols += CROCKFORD[(bitBuf >>> bitsInBuf) & 0x1f];
    }
    return `ESQ-${symbols.slice(0, 4)}-${symbols.slice(4, 8)}-${symbols.slice(8, 12)}`;
  }

  function normalizeShortKeyId(raw) {
    if (typeof raw !== 'string') return null;
    let cleaned = '';
    for (const ch of raw.trim().toUpperCase()) {
      if (ch === '-' || ch === ' ') continue;
      if (ch === 'I' || ch === 'L') cleaned += '1';
      else if (ch === 'O') cleaned += '0';
      else cleaned += ch;
    }
    const body = cleaned.startsWith('ESQ') ? cleaned.slice(3) : cleaned;
    if (body.length !== 12) return null;
    for (const ch of body) {
      if (!CROCKFORD.includes(ch)) return null;
    }
    return `ESQ-${body.slice(0, 4)}-${body.slice(4, 8)}-${body.slice(8, 12)}`;
  }

  async function inflateStream(compressed, format, maxBytes) {
    if (typeof DecompressionStream !== 'function') {
      throw new Error('DecompressionStream unavailable');
    }
    const ds = new DecompressionStream(format);
    const writer = ds.writable.getWriter();
    const reader = ds.readable.getReader();
    const writePromise = writer.write(compressed).then(() => writer.close());
    writePromise.catch(() => {});

    const chunks = [];
    let total = 0;
    try {
      while (true) {
        const { done, value } = await reader.read();
        if (done) break;
        total += value.length;
        if (total > maxBytes) {
          await reader.cancel();
          throw new Error('Decompressed data exceeds safety limit');
        }
        chunks.push(value);
      }
    } finally {
      reader.releaseLock();
    }
    await writePromise;
    return concatBytes(chunks);
  }

  function paethPredictor(a, b, c) {
    const p = a + b - c;
    const pa = Math.abs(p - a);
    const pb = Math.abs(p - b);
    const pc = Math.abs(p - c);
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
  }

  function unfilterPngRows(raw, width, height, bpp) {
    const stride = width * bpp;
    const expected = height * (1 + stride);
    if (raw.length !== expected) {
      throw new Error('Unexpected PNG scanline buffer size');
    }
    const out = new Uint8Array(height * stride);
    for (let y = 0; y < height; y++) {
      const filter = raw[y * (1 + stride)];
      const srcOff = y * (1 + stride) + 1;
      const dstOff = y * stride;
      const prevOff = (y - 1) * stride;
      if (filter === 0) {
        out.set(raw.subarray(srcOff, srcOff + stride), dstOff);
      } else if (filter === 1) {
        for (let x = 0; x < stride; x++) {
          const left = x >= bpp ? out[dstOff + x - bpp] : 0;
          out[dstOff + x] = (raw[srcOff + x] + left) & 0xff;
        }
      } else if (filter === 2) {
        for (let x = 0; x < stride; x++) {
          const up = y > 0 ? out[prevOff + x] : 0;
          out[dstOff + x] = (raw[srcOff + x] + up) & 0xff;
        }
      } else if (filter === 3) {
        for (let x = 0; x < stride; x++) {
          const left = x >= bpp ? out[dstOff + x - bpp] : 0;
          const up = y > 0 ? out[prevOff + x] : 0;
          out[dstOff + x] = (raw[srcOff + x] + ((left + up) >>> 1)) & 0xff;
        }
      } else if (filter === 4) {
        for (let x = 0; x < stride; x++) {
          const left = x >= bpp ? out[dstOff + x - bpp] : 0;
          const up = y > 0 ? out[prevOff + x] : 0;
          const upLeft = y > 0 && x >= bpp ? out[prevOff + x - bpp] : 0;
          out[dstOff + x] = (raw[srcOff + x] + paethPredictor(left, up, upLeft)) & 0xff;
        }
      } else {
        throw new Error(`Unsupported PNG filter ${filter}`);
      }
    }
    return out;
  }

  function isPng(bytes) {
    return bytes.length >= 8 && bytesEqual(bytes.subarray(0, 8), PNG_SIG);
  }

  function parseItxtKeyword(data) {
    const nul = data.indexOf(0);
    if (nul <= 0) return { keyword: '', text: '' };
    const keyword = TEXT_DEC.decode(data.subarray(0, nul));
    let pos = nul + 1;
    if (pos + 2 > data.length) return { keyword, text: '' };
    const compFlag = data[pos++];
    pos++; // compression method
    const langEnd = data.indexOf(0, pos);
    if (langEnd < 0) return { keyword, text: '' };
    pos = langEnd + 1;
    const transEnd = data.indexOf(0, pos);
    if (transEnd < 0) return { keyword, text: '' };
    pos = transEnd + 1;
    const textBytes = compFlag === 0 ? data.subarray(pos) : new Uint8Array(0);
    return { keyword, text: TEXT_DEC.decode(textBytes) };
  }

  async function inspectPngBytes(bytes) {
    if (!isPng(bytes)) {
      throw new Error('Invalid PNG signature');
    }
    let pos = 8;
    let width = 0;
    let height = 0;
    let bitDepth = 0;
    let colorType = -1;
    let interlace = 0;
    let sawIhdr = false;
    let sawIend = false;
    const idatParts = [];
    const bareParts = [PNG_SIG];
    let esQpText = null;
    let xmpText = null;

    while (pos < bytes.length) {
      if (pos + 12 > bytes.length) throw new Error('Truncated PNG chunk');
      const len = readU32Be(bytes, pos);
      const type = String.fromCharCode(bytes[pos + 4], bytes[pos + 5], bytes[pos + 6], bytes[pos + 7]);
      const dataStart = pos + 8;
      const dataEnd = dataStart + len;
      const chunkEnd = dataEnd + 4;
      if (chunkEnd > bytes.length) throw new Error('Truncated PNG chunk payload');
      const expectedCrc = readU32Be(bytes, dataEnd);
      const actualCrc = crc32(bytes, pos + 4, 4 + len);
      if (actualCrc !== expectedCrc) {
        throw new Error(`Invalid CRC32 in chunk ${type}`);
      }
      const data = bytes.subarray(dataStart, dataEnd);
      const fullChunk = bytes.subarray(pos, chunkEnd);

      let excludeFromArtifact = false;
      if (type === 'IHDR') {
        if (len !== 13 || sawIhdr) throw new Error('Invalid IHDR');
        sawIhdr = true;
        width = readU32Be(data, 0);
        height = readU32Be(data, 4);
        bitDepth = data[8];
        colorType = data[9];
        const comp = data[10];
        const filt = data[11];
        interlace = data[12];
        if (width === 0 || height === 0 || width > MAX_PNG_DIM || height > MAX_PNG_DIM) {
          throw new Error('PNG dimensions out of bounds');
        }
        if (comp !== 0 || filt !== 0) throw new Error('Unsupported PNG header flags');
      } else if (type === 'IDAT') {
        idatParts.push(data);
      } else if (type === 'esQp') {
        esQpText = TEXT_DEC_STRICT.decode(data);
        excludeFromArtifact = true;
      } else if (type === 'iTXt') {
        const parsed = parseItxtKeyword(data);
        if (parsed.keyword === XMP_KEYWORD) {
          xmpText = parsed.text;
          excludeFromArtifact = true;
        }
      } else if (type === 'IEND') {
        if (len !== 0) throw new Error('Invalid IEND');
        sawIend = true;
      }

      if (!excludeFromArtifact) {
        bareParts.push(fullChunk);
      }
      pos = chunkEnd;
      if (sawIend) break;
    }

    if (!sawIhdr || !sawIend) throw new Error('Incomplete PNG structure');
    const bareBytes = concatBytes(bareParts);
    const artifactSha256 = await sha256Hex(bareBytes);

    let canonicalPixelsSha256 = null;
    let perceptual = null;
    let channels = 0;
    let exactPixelsSupported = false;

    if (bitDepth === 8 && interlace === 0 && (colorType === 2 || colorType === 6)) {
      channels = colorType === 2 ? 3 : 4;
      const rawExpected = height * (1 + width * channels);
      if (rawExpected > MAX_PNG_RAW_BYTES) throw new Error('PNG raw image exceeds safety limit');
      const idat = concatBytes(idatParts);
      const inflated = await inflateStream(idat, 'deflate', rawExpected);
      const pixels = unfilterPngRows(inflated, width, height, channels);
      exactPixelsSupported = true;
      canonicalPixelsSha256 = await computeCanonicalPixelsSha256(width, height, channels, pixels);
      perceptual = computePerceptualHashes(pixels, width, height, channels);
    }

    return {
      format: 'png',
      width,
      height,
      channels,
      bitDepth,
      colorType,
      exactPixelsSupported,
      artifactSha256,
      canonicalPixelsSha256,
      perceptual,
      esQpText,
      xmpText,
    };
  }

  async function computeCanonicalPixelsSha256(width, height, channels, pixels) {
    const header = concatBytes([
      DOMAIN_PIXELS,
      u32LeBytes(width),
      u32LeBytes(height),
      new Uint8Array([channels & 0xff]),
      pixels,
    ]);
    return sha256Hex(header);
  }

  function lumaOnWhite(r, g, b, a) {
    let rr = r;
    let gg = g;
    let bb = b;
    if (a < 255) {
      rr = Math.floor((r * a + 255 * (255 - a) + 127) / 255);
      gg = Math.floor((g * a + 255 * (255 - a) + 127) / 255);
      bb = Math.floor((b * a + 255 * (255 - a) + 127) / 255);
    }
    return Math.floor((299 * rr + 587 * gg + 114 * bb + 500) / 1000);
  }

  function sampleBoxGrid(pixels, width, height, channels, gridW, gridH) {
    const grid = new Float64Array(gridW * gridH);
    for (let gy = 0; gy < gridH; gy++) {
      let y0;
      let y1;
      if (height < gridH) {
        y0 = Math.floor(((gy + 0.5) * height) / gridH);
        y1 = y0 + 1;
      } else {
        y0 = Math.floor((gy * height) / gridH);
        y1 = Math.floor(((gy + 1) * height) / gridH);
        if (y1 <= y0) y1 = y0 + 1;
      }
      for (let gx = 0; gx < gridW; gx++) {
        let x0;
        let x1;
        if (width < gridW) {
          x0 = Math.floor(((gx + 0.5) * width) / gridW);
          x1 = x0 + 1;
        } else {
          x0 = Math.floor((gx * width) / gridW);
          x1 = Math.floor(((gx + 1) * width) / gridW);
          if (x1 <= x0) x1 = x0 + 1;
        }
        let sum = 0;
        let count = 0;
        for (let y = y0; y < y1; y++) {
          const rowOff = y * width * channels;
          for (let x = x0; x < x1; x++) {
            const o = rowOff + x * channels;
            const a = channels === 4 ? pixels[o + 3] : 255;
            sum += lumaOnWhite(pixels[o], pixels[o + 1], pixels[o + 2], a);
            count++;
          }
        }
        grid[gy * gridW + gx] = count > 0 ? sum / count : 0;
      }
    }
    return grid;
  }

  function computePerceptualHashes(pixels, width, height, channels) {
    const g32 = sampleBoxGrid(pixels, width, height, channels, 32, 32);
    // DCT-II 2D séparable (bloc basse fréquence 8x8)
    const tmp = new Float64Array(32 * 8);
    for (let y = 0; y < 32; y++) {
      for (let u = 0; u < 8; u++) {
        let acc = 0;
        const cOff = u * 32;
        const gOff = y * 32;
        for (let x = 0; x < 32; x++) acc += g32[gOff + x] * COS_TABLE[cOff + x];
        tmp[y * 8 + u] = acc;
      }
    }
    const low = new Float64Array(64);
    for (let v = 0; v < 8; v++) {
      const cOff = v * 32;
      for (let u = 0; u < 8; u++) {
        let acc = 0;
        for (let y = 0; y < 32; y++) acc += tmp[y * 8 + u] * COS_TABLE[cOff + y];
        low[v * 8 + u] = acc;
      }
    }
    const ac = Array.from(low.subarray(1)).sort((a, b) => a - b);
    const median = ac[31];
    let phash = 0n;
    for (let i = 1; i < 64; i++) {
      if (low[i] > median) phash |= 1n << BigInt(i);
    }

    const g98 = sampleBoxGrid(pixels, width, height, channels, 9, 8);
    let dhash = 0n;
    for (let y = 0; y < 8; y++) {
      for (let x = 0; x < 8; x++) {
        if (g98[y * 9 + x] > g98[y * 9 + x + 1]) {
          dhash |= 1n << BigInt(y * 8 + x);
        }
      }
    }

    const phashHex = phash.toString(16).padStart(16, '0');
    const dhashHex = dhash.toString(16).padStart(16, '0');
    return {
      phash64: phashHex,
      dhash64: dhashHex,
      isccStyleVisualId: `ESQ-SB1:${phashHex}:${dhashHex}`,
    };
  }

  function hammingDistanceHex64(aHex, bHex) {
    if (typeof aHex !== 'string' || typeof bHex !== 'string') return null;
    if (!/^[0-9a-fA-F]{16}$/.test(aHex) || !/^[0-9a-fA-F]{16}$/.test(bHex)) return null;
    let x = BigInt('0x' + aHex) ^ BigInt('0x' + bHex);
    let dist = 0;
    while (x > 0n) {
      x &= x - 1n;
      dist++;
    }
    return dist;
  }

  function isZip(bytes) {
    return bytes.length >= 22 && bytes[0] === 0x50 && bytes[1] === 0x4b;
  }

  function isSafeZipPath(path) {
    if (!path || path.startsWith('/') || path.startsWith('\\') || path.includes('\\') || path.includes('\0')) {
      return false;
    }
    if (path.length >= 2 && path[1] === ':') return false;
    const parts = path.split('/');
    for (const seg of parts) {
      if (seg === '..' || seg === '.') return false;
    }
    return true;
  }

  async function readZipEntries(bytes) {
    // Recherche EOCD depuis la fin (commentaire ZIP max 65535 octets).
    const minOff = Math.max(0, bytes.length - 65557);
    let eocd = -1;
    for (let i = bytes.length - 22; i >= minOff; i--) {
      if (bytes[i] === 0x50 && bytes[i + 1] === 0x4b && bytes[i + 2] === 0x05 && bytes[i + 3] === 0x06) {
        const commentLen = readU16Le(bytes, i + 20);
        if (i + 22 + commentLen === bytes.length) {
          eocd = i;
          break;
        }
      }
    }
    if (eocd < 0) throw new Error('Invalid ZIP central directory');
    const entryCount = readU16Le(bytes, eocd + 10);
    const cdSize = readU32Le(bytes, eocd + 12);
    const cdOff = readU32Le(bytes, eocd + 16);
    if (entryCount > MAX_ZIP_ENTRIES || cdOff + cdSize > eocd) {
      throw new Error('ZIP directory out of bounds');
    }

    const entries = new Map();
    let pos = cdOff;
    let totalOut = 0;

    for (let i = 0; i < entryCount; i++) {
      if (pos + 46 > eocd) throw new Error('Truncated ZIP entry header');
      if (readU32Le(bytes, pos) !== 0x02014b50) throw new Error('Bad ZIP central signature');
      const method = readU16Le(bytes, pos + 10);
      const expectedCrc = readU32Le(bytes, pos + 16);
      const compSize = readU32Le(bytes, pos + 20);
      const uncompSize = readU32Le(bytes, pos + 24);
      const nameLen = readU16Le(bytes, pos + 28);
      const extraLen = readU16Le(bytes, pos + 30);
      const commentLen = readU16Le(bytes, pos + 32);
      const localOff = readU32Le(bytes, pos + 42);
      if (pos + 46 + nameLen + extraLen + commentLen > eocd) throw new Error('Truncated ZIP entry metadata');
      const name = TEXT_DEC_STRICT.decode(bytes.subarray(pos + 46, pos + 46 + nameLen));
      pos += 46 + nameLen + extraLen + commentLen;

      if (!isSafeZipPath(name)) throw new Error(`Unsafe ZIP entry path: ${name}`);
      if (name.endsWith('/')) continue;
      if (uncompSize > MAX_ZIP_ENTRY_BYTES) throw new Error(`ZIP entry too large: ${name}`);
      totalOut += uncompSize;
      if (totalOut > MAX_ZIP_TOTAL_BYTES) throw new Error('ZIP archive exceeds safety limit');

      if (localOff + 30 > bytes.length || readU32Le(bytes, localOff) !== 0x04034b50) {
        throw new Error('Bad ZIP local header');
      }
      const lNameLen = readU16Le(bytes, localOff + 26);
      const lExtraLen = readU16Le(bytes, localOff + 28);
      const dataStart = localOff + 30 + lNameLen + lExtraLen;
      if (dataStart + compSize > bytes.length) throw new Error('Truncated ZIP entry data');
      const compData = bytes.subarray(dataStart, dataStart + compSize);

      let raw;
      if (method === 0) {
        raw = compData.slice();
      } else if (method === 8) {
        raw = await inflateStream(compData, 'deflate-raw', MAX_ZIP_ENTRY_BYTES);
      } else {
        throw new Error(`Unsupported ZIP compression method ${method}`);
      }
      if (raw.length !== uncompSize) throw new Error(`ZIP size mismatch: ${name}`);
      if (crc32(raw) !== expectedCrc) throw new Error(`ZIP CRC mismatch: ${name}`);
      if (entries.has(name)) throw new Error(`Duplicate ZIP entry: ${name}`);
      entries.set(name, raw);
    }

    return entries;
  }

  async function computeOraEntriesSha256(entries) {
    const names = Array.from(entries.keys())
      .filter((n) => n !== 'META-INF/esquisse-proof.json')
      .sort((a, b) => {
        const ba = TEXT_ENC.encode(a);
        const bb = TEXT_ENC.encode(b);
        const min = Math.min(ba.length, bb.length);
        for (let i = 0; i < min; i++) {
          if (ba[i] !== bb[i]) return ba[i] - bb[i];
        }
        return ba.length - bb.length;
      });
    const parts = [];
    for (const name of names) {
      const digestHex = await sha256Hex(entries.get(name));
      parts.push(TEXT_ENC.encode(name));
      parts.push(new Uint8Array([0]));
      parts.push(TEXT_ENC.encode(digestHex + '\n'));
    }
    return sha256Hex(concatBytes(parts));
  }

  async function importP256PublicKey(spkiBytes) {
    return root.crypto.subtle.importKey(
      'spki',
      spkiBytes,
      { name: 'ECDSA', namedCurve: 'P-256' },
      false,
      ['verify'],
    );
  }

  async function verifyEs256Signature(spkiBytes, sigRaw64, messageBytes) {
    if (!spkiBytes || !sigRaw64 || sigRaw64.length !== 64) return false;
    try {
      const key = await importP256PublicKey(spkiBytes);
      return await root.crypto.subtle.verify(
        { name: 'ECDSA', hash: 'SHA-256' },
        key,
        sigRaw64,
        messageBytes,
      );
    } catch (_) {
      return false;
    }
  }

  // --- Lecteur ASN.1 DER borné pour reçus RFC 3161 (.tsr) ---

  function readDerTlv(bytes, off, limit) {
    if (off + 2 > limit) return null;
    const tag = bytes[off];
    let pos = off + 1;
    let len = bytes[pos++];
    if ((len & 0x80) !== 0) {
      const numBytes = len & 0x7f;
      if (numBytes === 0 || numBytes > 4 || pos + numBytes > limit) return null;
      len = 0;
      for (let i = 0; i < numBytes; i++) {
        len = (len * 256) + bytes[pos++];
      }
      if (len < 0x80) return null;
    }
    if (pos + len > limit) return null;
    return { tag, start: off, valStart: pos, len, end: pos + len };
  }

  function findTstInfoInDer(bytes, off, limit) {
    let pos = off;
    while (pos < limit) {
      const tlv = readDerTlv(bytes, pos, limit);
      if (!tlv) return null;
      if (tlv.tag === 0x06 && bytesEqual(bytes.subarray(tlv.valStart, tlv.end), TSTINFO_OID)) {
        const next = readDerTlv(bytes, tlv.end, limit);
        if (next && next.tag === 0xa0) {
          const oct = readDerTlv(bytes, next.valStart, next.end);
          if (oct && oct.tag === 0x04) {
            return bytes.subarray(oct.valStart, oct.end);
          }
        }
      }
      if (tlv.tag === 0x30 || tlv.tag === 0x31 || (tlv.tag & 0xe0) === 0xa0) {
        const found = findTstInfoInDer(bytes, tlv.valStart, tlv.end);
        if (found) return found;
      }
      pos = tlv.end;
    }
    return null;
  }

  function inspectRfc3161Tsr(bytes, expectedDigestBytes) {
    const resp = readDerTlv(bytes, 0, bytes.length);
    if (!resp || resp.tag !== 0x30 || resp.end !== bytes.length) {
      return { kind: 'rfc3161', valid: false, reason: 'Malformed DER TimeStampResp' };
    }
    const statusInfo = readDerTlv(bytes, resp.valStart, resp.end);
    if (!statusInfo || statusInfo.tag !== 0x30) {
      return { kind: 'rfc3161', valid: false, reason: 'Missing PKIStatusInfo' };
    }
    const statusInt = readDerTlv(bytes, statusInfo.valStart, statusInfo.end);
    if (!statusInt || statusInt.tag !== 0x02 || statusInt.len !== 1) {
      return { kind: 'rfc3161', valid: false, reason: 'Missing PKIStatus' };
    }
    const statusCode = bytes[statusInt.valStart];
    if (statusCode !== 0 && statusCode !== 1) {
      return { kind: 'rfc3161', valid: false, reason: `TSA rejected status=${statusCode}` };
    }
    const tstBytes = findTstInfoInDer(bytes, statusInfo.end, resp.end);
    if (!tstBytes) {
      return { kind: 'rfc3161', valid: false, reason: 'Missing TSTInfo payload' };
    }
    const tst = readDerTlv(tstBytes, 0, tstBytes.length);
    if (!tst || tst.tag !== 0x30) {
      return { kind: 'rfc3161', valid: false, reason: 'Invalid TSTInfo sequence' };
    }
    const ver = readDerTlv(tstBytes, tst.valStart, tst.end);
    const policy = ver ? readDerTlv(tstBytes, ver.end, tst.end) : null;
    const msgImprint = policy ? readDerTlv(tstBytes, policy.end, tst.end) : null;
    const serial = msgImprint ? readDerTlv(tstBytes, msgImprint.end, tst.end) : null;
    const genTime = serial ? readDerTlv(tstBytes, serial.end, tst.end) : null;
    if (!msgImprint || msgImprint.tag !== 0x30 || !genTime || genTime.tag !== 0x18) {
      return { kind: 'rfc3161', valid: false, reason: 'Missing messageImprint or genTime' };
    }
    const algId = readDerTlv(tstBytes, msgImprint.valStart, msgImprint.end);
    const hashed = algId ? readDerTlv(tstBytes, algId.end, msgImprint.end) : null;
    if (!algId || algId.tag !== 0x30 || !hashed || hashed.tag !== 0x04) {
      return { kind: 'rfc3161', valid: false, reason: 'Invalid messageImprint fields' };
    }
    const oid = readDerTlv(tstBytes, algId.valStart, algId.end);
    if (!oid || oid.tag !== 0x06 || !bytesEqual(tstBytes.subarray(oid.valStart, oid.end), SHA256_OID)) {
      return { kind: 'rfc3161', valid: false, reason: 'Unsupported hash algorithm (SHA-256 required)' };
    }
    const receiptDigest = tstBytes.subarray(hashed.valStart, hashed.end);
    const matches = expectedDigestBytes ? bytesEqual(receiptDigest, expectedDigestBytes) : true;
    const genTimeStr = TEXT_DEC.decode(tstBytes.subarray(genTime.valStart, genTime.end));
    return {
      kind: 'rfc3161',
      valid: matches,
      digestHex: toHex(receiptDigest),
      genTime: genTimeStr,
      reason: matches ? 'OK' : 'messageImprint mismatch',
    };
  }

  function inspectOtsProof(bytes, expectedDigestBytes) {
    if (bytes.length < OTS_MAGIC.length + 2 + 32 + 1) {
      return { kind: 'opentimestamps', valid: false, reason: 'Truncated .ots file' };
    }
    if (!bytesEqual(bytes.subarray(0, OTS_MAGIC.length), OTS_MAGIC)) {
      return { kind: 'opentimestamps', valid: false, reason: 'Invalid OpenTimestamps magic' };
    }
    let pos = OTS_MAGIC.length;
    const version = bytes[pos++];
    if (version !== 0x01) {
      return { kind: 'opentimestamps', valid: false, reason: `Unsupported .ots version ${version}` };
    }
    const hashOp = bytes[pos++];
    if (hashOp !== 0x08) {
      return { kind: 'opentimestamps', valid: false, reason: 'Unsupported .ots hash op (SHA-256 required)' };
    }
    const digest = bytes.subarray(pos, pos + 32);
    const matches = expectedDigestBytes ? bytesEqual(digest, expectedDigestBytes) : true;
    return {
      kind: 'opentimestamps',
      valid: matches,
      digestHex: toHex(digest),
      reason: matches ? 'OK (structural check)' : 'digest mismatch',
    };
  }

  function inspectReceiptBytes(bytes, expectedDigestBytes) {
    if (!bytes || bytes.length === 0) return { kind: 'unknown', valid: false, reason: 'Empty receipt' };
    if (bytes.length >= OTS_MAGIC.length && bytesEqual(bytes.subarray(0, OTS_MAGIC.length), OTS_MAGIC)) {
      return inspectOtsProof(bytes, expectedDigestBytes);
    }
    return inspectRfc3161Tsr(bytes, expectedDigestBytes);
  }

  function parseQrKeyPayload(raw) {
    if (typeof raw !== 'string') return null;
    const trimmed = raw.trim();
    if (!trimmed.startsWith('ESQKEY1|')) return null;
    const parts = trimmed.slice('ESQKEY1|'.length).split('|');
    let idRaw = null;
    let fpRaw = null;
    let nameRaw = null;
    for (const part of parts) {
      const eq = part.indexOf('=');
      if (eq <= 0) return null;
      const key = part.slice(0, eq);
      const val = part.slice(eq + 1);
      if (key === 'id') idRaw = val;
      else if (key === 'fp') fpRaw = val;
      else if (key === 'name') nameRaw = val;
      else return null;
    }
    if (!fpRaw || !/^[0-9a-fA-F]{64}$/.test(fpRaw.trim())) return null;
    const fp = fpRaw.trim().toLowerCase();
    const derivedId = shortKeyIdFromFingerprint(fp);
    if (!derivedId) return null;
    if (idRaw !== null) {
      const normId = normalizeShortKeyId(idRaw);
      if (!normId || normId !== derivedId) return null;
    }
    let artistName = '';
    if (nameRaw !== null) {
      try {
        artistName = decodeURIComponent(nameRaw).trim();
      } catch (_) {
        return null;
      }
    }
    return { shortId: derivedId, fingerprintSha256: fp, artistName };
  }

  // --- Vérification de certificat 2 niveaux (Clé d'atelier -> Sceau d'appareil) ---

  async function verifyArtistIdentity(artistIdentity, deviceFingerprintHex) {
    if (!artistIdentity || typeof artistIdentity !== 'object') return null;
    const masterSpki = base64UrlDecode(artistIdentity.master_public_key_spki_b64 || '');
    const cert = artistIdentity.device_seal_cert || {};
    const certPayload = base64UrlDecode(cert.payload_utf8_b64 || '');
    const certSig = base64UrlDecode(cert.sig_b64 || '');
    if (!masterSpki || masterSpki.length === 0 || !certPayload || certPayload.length === 0 || !certSig) {
      return { valid: false, reason: 'Incomplete artist_identity certificate' };
    }
    const masterFp = await sha256Hex(masterSpki);
    if (artistIdentity.master_fingerprint_sha256 &&
        artistIdentity.master_fingerprint_sha256.toLowerCase() !== masterFp) {
      return { valid: false, reason: 'master_fingerprint_sha256 mismatch' };
    }
    const certOk = await verifyEs256Signature(masterSpki, certSig, concatBytes([DOMAIN_DEVICE_CERT, certPayload]));
    if (!certOk) return { valid: false, reason: 'Invalid device_seal_cert signature' };

    let payloadObj;
    try {
      payloadObj = JSON.parse(TEXT_DEC_STRICT.decode(certPayload));
    } catch (_) {
      return { valid: false, reason: 'Invalid device_seal_cert JSON' };
    }
    if (!payloadObj || typeof payloadObj !== 'object') {
      return { valid: false, reason: 'Invalid device_seal_cert JSON' };
    }
    if ((payloadObj.device_fingerprint_sha256 || '').toLowerCase() !== deviceFingerprintHex ||
        (payloadObj.master_fingerprint_sha256 || '').toLowerCase() !== masterFp) {
      return { valid: false, reason: 'device_seal_cert fingerprint mismatch' };
    }
    return {
      valid: true,
      masterFp,
      masterShortId: shortKeyIdFromFingerprint(masterFp),
      masterSpki,
    };
  }

  function rotationPayloadBindsNewKey(payloadBytes, oldFpHex, newFpHex) {
    const text = TEXT_DEC.decode(payloadBytes).trim();
    try {
      const obj = JSON.parse(text);
      if (!obj || typeof obj !== 'object') return false;
      const declaredNew = String(obj.new_fingerprint_sha256 || obj.new_key_fingerprint_sha256 || '').toLowerCase();
      if (declaredNew !== newFpHex) return false;
      if (obj.old_fingerprint_sha256 && String(obj.old_fingerprint_sha256).toLowerCase() !== oldFpHex) return false;
      return true;
    } catch (_) {
      const parts = text.toLowerCase().split(':');
      if (parts[0] !== 'rotate') return false;
      return (parts[1] === oldFpHex && parts[2] === newFpHex) || parts[1] === newFpHex;
    }
  }

  // --- Vérification de fiche de clé (.esqkey.json / esquisse-keys.json) ---

  async function evaluateKeyTrust(keyFingerprintHex, expectedInput, keyCardJson, verifiedArtist = null) {
    const out = {
      status: 'none',
      artistLabel: null,
      revoked: false,
      rotatedFrom: null,
      matchesExpected: null,
      shortId: shortKeyIdFromFingerprint(keyFingerprintHex),
      masterShortId: verifiedArtist && verifiedArtist.valid ? verifiedArtist.masterShortId : null,
      masterFp: verifiedArtist && verifiedArtist.valid ? verifiedArtist.masterFp : null,
    };

    const masterFp = verifiedArtist && verifiedArtist.valid ? verifiedArtist.masterFp : null;
    const masterShort = verifiedArtist && verifiedArtist.valid ? verifiedArtist.masterShortId : null;

    if (expectedInput && expectedInput.trim().length > 0) {
      const clean = expectedInput.trim();
      const qr = parseQrKeyPayload(clean);
      if (qr) {
        out.matchesExpected = qr.fingerprintSha256 === keyFingerprintHex ||
          (masterFp !== null && qr.fingerprintSha256 === masterFp);
        if (out.matchesExpected && qr.artistName) {
          out.artistLabel = qr.artistName;
        }
      } else {
        const normShort = normalizeShortKeyId(clean);
        if (normShort) {
          out.matchesExpected = normShort === out.shortId || (masterShort !== null && normShort === masterShort);
        } else {
          const cleanHex = clean.replace(/\s+/g, '').toLowerCase();
          out.matchesExpected = /^[0-9a-f]{64}$/.test(cleanHex) &&
            (cleanHex === keyFingerprintHex || (masterFp !== null && cleanHex === masterFp));
        }
      }
      out.status = out.matchesExpected ? 'match' : 'mismatch';
    }

    if (!keyCardJson) return out;
    let parsed;
    try {
      parsed = JSON.parse(keyCardJson);
    } catch (_) {
      return out;
    }
    const cards = Array.isArray(parsed)
      ? parsed
      : Array.isArray(parsed.keys)
        ? parsed.keys
        : [parsed];

    for (const card of cards) {
      if (!card || typeof card !== 'object') continue;
      const spki = base64UrlDecode(card.public_key_spki_b64 || '');
      if (!spki || spki.length === 0) continue;
      const fp = await sha256Hex(spki);
      if (card.key_fingerprint_sha256 && card.key_fingerprint_sha256.toLowerCase() !== fp) continue;

      // Révocation d'un sceau d'appareil signée par la clé d'atelier (post-perte).
      if (masterFp && fp === masterFp && Array.isArray(card.revoked_devices)) {
        for (const rd of card.revoked_devices) {
          if (!rd || typeof rd !== 'object') continue;
          const rPayload = base64UrlDecode(rd.payload_utf8_b64 || '');
          const rSig = base64UrlDecode(rd.sig_b64 || '');
          if (!rPayload || !rSig) continue;
          const ok = await verifyEs256Signature(spki, rSig, concatBytes([DOMAIN_REVOKE, rPayload]));
          if (!ok) continue;
          const text = TEXT_DEC.decode(rPayload);
          let matchesDevice = false;
          try {
            const pObj = JSON.parse(text);
            if (pObj && typeof pObj === 'object') {
              const target = String(pObj.revoked_device_fingerprint_sha256 || pObj.device_fingerprint_sha256 || '').toLowerCase();
              matchesDevice = target === keyFingerprintHex;
            }
          } catch (_) {
            matchesDevice = text.toLowerCase().startsWith(`revoke:${keyFingerprintHex}`);
          }
          if (matchesDevice) {
            out.revoked = true;
            out.status = 'revoked';
            out.artistLabel = typeof card.artist_name === 'string' ? card.artist_name : out.artistLabel;
            return out;
          }
        }
      }

      let cardRevoked = card.revoked === true;
      if (card.revocation && typeof card.revocation === 'object') {
        const revSig = card.revocation.sig_b64 ? base64UrlDecode(card.revocation.sig_b64) : null;
        const revPayload = (card.revocation.payload_utf8_b64 ? base64UrlDecode(card.revocation.payload_utf8_b64) : null) ||
          (card.revocation.payload_utf8 ? TEXT_ENC.encode(card.revocation.payload_utf8) : null);
        if (revSig && revPayload && revPayload.length > 0) {
          cardRevoked = cardRevoked || await verifyEs256Signature(spki, revSig, concatBytes([DOMAIN_REVOKE, revPayload]));
        }
      }

      if (fp === keyFingerprintHex || (masterFp && fp === masterFp)) {
        if (typeof card.artist_name === 'string' && card.artist_name.trim()) {
          out.artistLabel = card.artist_name;
        } else if (typeof card.label === 'string' && card.label.trim()) {
          out.artistLabel = card.label;
        }
        if (cardRevoked) {
          out.revoked = true;
          out.status = 'revoked';
          return out;
        }
        if (out.status === 'none') out.status = 'card_ok';
      }

      if (!cardRevoked && card.rotation && typeof card.rotation === 'object') {
        const rot = card.rotation;
        const newSpki = rot.new_public_key_spki_b64 ? base64UrlDecode(rot.new_public_key_spki_b64) : null;
        const rotSig = rot.sig_b64 ? base64UrlDecode(rot.sig_b64) : null;
        const rotPayload = (rot.payload_utf8_b64 ? base64UrlDecode(rot.payload_utf8_b64) : null) ||
          (rot.payload_utf8 ? TEXT_ENC.encode(rot.payload_utf8) : null);
        if (newSpki && rotSig && rotPayload && rotPayload.length > 0) {
          const newFp = await sha256Hex(newSpki);
          const ok = await verifyEs256Signature(spki, rotSig, concatBytes([DOMAIN_ROTATE, rotPayload]));
          if (ok &&
              rotationPayloadBindsNewKey(rotPayload, fp, newFp) &&
              (newFp === keyFingerprintHex || (masterFp && newFp === masterFp))) {
            out.rotatedFrom = shortKeyIdFromFingerprint(fp);
            if (typeof card.artist_name === 'string' && card.artist_name.trim()) {
              out.artistLabel = card.artist_name;
            }
            if (out.status === 'none') out.status = 'card_rotated';
          }
        }
      }
    }
    return out;
  }

  async function extractEnvelopeFromCompanion(companionBytes) {
    if (!companionBytes) return null;
    if (isZip(companionBytes)) {
      const zip = await readZipEntries(companionBytes);
      const envBytes = zip.get('proof_envelope.json');
      if (!envBytes) throw new Error('Missing proof_envelope.json in .esqproof');
      const receipts = [];
      for (const [name, data] of zip.entries()) {
        if (name.startsWith('timestamps/') && (name.endsWith('.tsr') || name.endsWith('.ots'))) {
          receipts.push({ name, bytes: data });
        }
      }
      return {
        envelopeText: TEXT_DEC_STRICT.decode(envBytes),
        hasJournal: zip.has('journal.bin'),
        zipReceipts: receipts,
        source: 'esqproof',
      };
    }
    return {
      envelopeText: TEXT_DEC_STRICT.decode(companionBytes),
      hasJournal: false,
      zipReceipts: [],
      source: 'esqproof.json',
    };
  }

  async function verifyBundle(input) {
    const {
      mainBytes,
      mainName = 'artwork',
      companionBytes = null,
      keyCardText = null,
      expectedFingerprint = '',
      externalReceiptBytes = null,
      copyPixels = null,
    } = input;

    let mainInfo = null;
    let envelopeSource = null;
    let envelopeText = null;
    let hasJournal = false;
    let zipReceipts = [];

    if (mainBytes && isPng(mainBytes)) {
      mainInfo = await inspectPngBytes(mainBytes);
      if (mainInfo.esQpText) {
        envelopeText = mainInfo.esQpText;
        envelopeSource = 'png-esQp';
      }
    } else if (mainBytes && isZip(mainBytes)) {
      const entries = await readZipEntries(mainBytes);
      if (entries.has('proof_envelope.json')) {
        hasJournal = entries.has('journal.bin');
        envelopeText = TEXT_DEC_STRICT.decode(entries.get('proof_envelope.json'));
        envelopeSource = 'esqproof';
        for (const [name, data] of entries.entries()) {
          if (name.startsWith('timestamps/') && (name.endsWith('.tsr') || name.endsWith('.ots'))) {
            zipReceipts.push({ name, bytes: data });
          }
        }
        mainInfo = { format: 'esqproof', hasJournal, artifactSha256: await sha256Hex(mainBytes) };
      } else if (entries.has('mergedimage.png')) {
        const oraEntriesSha256 = await computeOraEntriesSha256(entries);
        const mergedInfo = await inspectPngBytes(entries.get('mergedimage.png'));
        mainInfo = {
          format: 'ora',
          width: mergedInfo.width,
          height: mergedInfo.height,
          exactPixelsSupported: mergedInfo.exactPixelsSupported,
          canonicalPixelsSha256: mergedInfo.canonicalPixelsSha256,
          perceptual: mergedInfo.perceptual,
          oraEntriesSha256,
          artifactSha256: await sha256Hex(mainBytes),
        };
        if (entries.has('META-INF/esquisse-proof.json')) {
          envelopeText = TEXT_DEC_STRICT.decode(entries.get('META-INF/esquisse-proof.json'));
          envelopeSource = 'ora-meta';
        }
      } else {
        throw new Error('Unrecognized ZIP archive (not .ora or .esqproof)');
      }
    } else if (mainBytes) {
      const textStart = mainBytes[0] === 0x7b;
      if (textStart && mainName.toLowerCase().endsWith('.json')) {
        envelopeText = TEXT_DEC_STRICT.decode(mainBytes);
        envelopeSource = 'esqproof.json';
        mainInfo = { format: 'esqproof.json', artifactSha256: await sha256Hex(mainBytes) };
      } else {
        mainInfo = {
          format: copyPixels ? copyPixels.format || 'image-copy' : 'binary',
          artifactSha256: await sha256Hex(mainBytes),
          exactPixelsSupported: false,
          perceptual: copyPixels
            ? computePerceptualHashes(copyPixels.pixels, copyPixels.width, copyPixels.height, copyPixels.channels)
            : null,
        };
      }
    }

    if (companionBytes) {
      const comp = await extractEnvelopeFromCompanion(companionBytes);
      if (comp) {
        envelopeText = comp.envelopeText;
        envelopeSource = comp.source;
        hasJournal = hasJournal || comp.hasJournal;
        zipReceipts = zipReceipts.concat(comp.zipReceipts);
      }
    }

    if (!envelopeText) {
      return {
        status: 'NO_PROOF_FOUND',
        mainInfo,
        envelopeSource: null,
      };
    }

    let envelope;
    try {
      envelope = JSON.parse(envelopeText);
    } catch (_) {
      return { status: 'INVALID_FORMAT', reason: 'Invalid envelope JSON', mainInfo };
    }

    const manifestBytes = base64UrlDecode(envelope.manifest_utf8_b64 || '');
    const sigObj = envelope.signature || {};
    const sigRaw64 = base64UrlDecode(sigObj.sig_b64 || '');
    const spkiBytes = base64UrlDecode(sigObj.public_key_spki_b64 || '');
    if (!manifestBytes || manifestBytes.length === 0 || !sigRaw64 || !spkiBytes) {
      return { status: 'INVALID_FORMAT', reason: 'Missing signature envelope fields', mainInfo };
    }

    const manifestSha256 = await sha256Hex(manifestBytes);
    if (envelope.manifest_sha256 && envelope.manifest_sha256.toLowerCase() !== manifestSha256) {
      return { status: 'INVALID_SIGNATURE', reason: 'manifest_sha256 mismatch', mainInfo };
    }

    const spkiSha256 = await sha256Hex(spkiBytes);
    if (sigObj.key_fingerprint_sha256 && sigObj.key_fingerprint_sha256.toLowerCase() !== spkiSha256) {
      return { status: 'INVALID_SIGNATURE', reason: 'key_fingerprint_sha256 mismatch', mainInfo };
    }

    const proofDigestBytes = await sha256(concatBytes([manifestBytes, sigRaw64]));
    const proofDigestHex = toHex(proofDigestBytes);
    if (envelope.proof_digest_sha256 && envelope.proof_digest_sha256.toLowerCase() !== proofDigestHex) {
      return { status: 'INVALID_SIGNATURE', reason: 'proof_digest_sha256 mismatch', mainInfo };
    }

    const sigValid = sigObj.alg === 'ES256' &&
      await verifyEs256Signature(spkiBytes, sigRaw64, concatBytes([DOMAIN_SIG, manifestBytes]));
    if (!sigValid) {
      return { status: 'INVALID_SIGNATURE', reason: 'ECDSA P-256 verification failed', mainInfo };
    }

    let manifest;
    try {
      manifest = JSON.parse(TEXT_DEC_STRICT.decode(manifestBytes));
    } catch (_) {
      return { status: 'INVALID_FORMAT', reason: 'Invalid manifest JSON', mainInfo };
    }

    const art = manifest.artifact || {};
    const ren = manifest.render || {};
    const ph = ren.perceptual_hashes || {};

    let artifactMatch = null;
    let pixelsMatch = null;
    let oraMatch = null;
    let phashDist = null;
    let dhashDist = null;
    let perceptualMatch = false;

    const isProofOnlyMain = !companionBytes && (!mainInfo || mainInfo.format === 'esqproof' || mainInfo.format === 'esqproof.json');

    if (mainInfo && mainInfo.format === 'png') {
      if (art.artifact_sha256) {
        artifactMatch = mainInfo.artifactSha256 === art.artifact_sha256.toLowerCase();
      }
      if (mainInfo.canonicalPixelsSha256 && ren.canonical_pixels_sha256) {
        pixelsMatch = mainInfo.canonicalPixelsSha256 === ren.canonical_pixels_sha256.toLowerCase();
      }
    } else if (mainInfo && mainInfo.format === 'ora') {
      if (art.ora_entries_sha256) {
        oraMatch = mainInfo.oraEntriesSha256 === art.ora_entries_sha256.toLowerCase();
      }
      if (mainInfo.canonicalPixelsSha256 && ren.canonical_pixels_sha256) {
        pixelsMatch = mainInfo.canonicalPixelsSha256 === ren.canonical_pixels_sha256.toLowerCase();
      }
    } else if (!isProofOnlyMain && mainInfo && mainInfo.artifactSha256 && art.artifact_sha256) {
      artifactMatch = mainInfo.artifactSha256 === art.artifact_sha256.toLowerCase();
    }

    if (mainInfo && mainInfo.perceptual && (ph.phash_64 || ph.dhash_64)) {
      phashDist = hammingDistanceHex64(mainInfo.perceptual.phash64, ph.phash_64);
      dhashDist = hammingDistanceHex64(mainInfo.perceptual.dhash64, ph.dhash_64);
      perceptualMatch = phashDist !== null && dhashDist !== null &&
        phashDist <= DEFAULT_PHASH_MAX_DIST && dhashDist <= DEFAULT_DHASH_MAX_DIST;
    }

    const verifiedArtist = sigObj.artist_identity
      ? await verifyArtistIdentity(sigObj.artist_identity, spkiSha256)
      : null;
    if (verifiedArtist && !verifiedArtist.valid) {
      return { status: 'INVALID_SIGNATURE', reason: verifiedArtist.reason, mainInfo };
    }

    const trust = await evaluateKeyTrust(spkiSha256, expectedFingerprint, keyCardText, verifiedArtist);

    const receipts = [];
    if (Array.isArray(envelope.external_timestamps)) {
      for (const ts of envelope.external_timestamps) {
        if (!ts || !ts.receipt_b64) continue;
        const rBytes = base64UrlDecode(ts.receipt_b64);
        if (rBytes && rBytes.length > 0) {
          receipts.push({
            source: ts.kind || 'embedded',
            ...inspectReceiptBytes(rBytes, proofDigestBytes),
          });
        } else {
          receipts.push({
            source: ts.kind || 'embedded',
            kind: ts.kind || 'unknown',
            valid: false,
            reason: 'Invalid base64url receipt',
          });
        }
      }
    }
    for (const zr of zipReceipts) {
      receipts.push({ source: zr.name, ...inspectReceiptBytes(zr.bytes, proofDigestBytes) });
    }
    if (externalReceiptBytes) {
      receipts.push({ source: 'uploaded', ...inspectReceiptBytes(externalReceiptBytes, proofDigestBytes) });
    }

    const hasExactMatch = (artifactMatch === true) || (pixelsMatch === true) || (oraMatch === true);
    const exactCheckFailed = (artifactMatch === false) || (pixelsMatch === false) || (oraMatch === false) ||
      (!isProofOnlyMain && !hasExactMatch);
    const hasInvalidReceipt = receipts.some((r) => !r.valid);

    let status;
    if (trust.revoked) {
      status = 'KEY_REVOKED';
    } else if (trust.matchesExpected === false) {
      status = 'TAMPERED_CONTENT';
    } else if (hasInvalidReceipt) {
      status = 'INVALID_RECEIPT';
    } else if (exactCheckFailed) {
      if (perceptualMatch && mainInfo && mainInfo.format !== 'ora' &&
          (envelopeSource === 'esqproof' || envelopeSource === 'esqproof.json' || mainInfo.format !== 'png')) {
        status = 'VERIFIED_PERCEPTUAL_COPY';
      } else {
        status = 'TAMPERED_CONTENT';
      }
    } else if (trust.status === 'none') {
      status = 'VERIFIED_UNTRUSTED_KEY';
    } else {
      status = 'VERIFIED_EXACT';
    }

    return {
      status,
      envelopeSource,
      hasJournal,
      mainInfo,
      manifest,
      manifestSha256,
      proofDigestHex,
      keyFingerprintSha256: spkiSha256,
      keyBacking: sigObj.key_backing || 'unknown',
      attestationCount: Array.isArray(sigObj.attestation_chain_pem) ? sigObj.attestation_chain_pem.length : 0,
      checks: {
        artifactMatch,
        pixelsMatch,
        oraMatch,
        signatureValid: true,
        phashDist,
        dhashDist,
        perceptualMatch,
      },
      trust,
      receipts,
    };
  }

  const api = {
    isPng,
    isZip,
    sha256,
    sha256Hex,
    toHex,
    fromHex,
    base64UrlDecode,
    base64UrlEncode,
    shortKeyIdFromFingerprint,
    normalizeShortKeyId,
    parseQrKeyPayload,
    computeCanonicalPixelsSha256,
    computePerceptualHashes,
    hammingDistanceHex64,
    inspectPngBytes,
    readZipEntries,
    computeOraEntriesSha256,
    inspectReceiptBytes,
    inspectRfc3161Tsr,
    inspectOtsProof,
    evaluateKeyTrust,
    verifyBundle,
    DEFAULT_PHASH_MAX_DIST,
    DEFAULT_DHASH_MAX_DIST,
  };

  root.EsquisseVerifier = api;
  if (typeof module !== 'undefined' && module.exports) {
    module.exports = api;
  }

  // --- Interface DOM (uniquement dans le navigateur) ---

  if (typeof document === 'undefined') return;

  let currentLang = document.body.dataset.pageLang === 'en' ? 'en' : 'fr';
  const langMode = document.body.dataset.langMode || 'static';
  let activePreviewUrl = null;

  function t(key) {
    return (I18N[currentLang] && I18N[currentLang][key]) || I18N.fr[key] || key;
  }

  function applyLanguage(lang) {
    currentLang = lang === 'en' ? 'en' : 'fr';
    document.documentElement.lang = currentLang;
    document.title = t('page_title');
    document.querySelectorAll('[data-i18n]').forEach((el) => {
      const k = el.getAttribute('data-i18n');
      if (k && I18N[currentLang][k]) {
        el.textContent = I18N[currentLang][k];
      }
    });
    document.querySelectorAll('[data-set-lang]').forEach((btn) => {
      btn.setAttribute('aria-pressed', btn.getAttribute('data-set-lang') === currentLang ? 'true' : 'false');
    });
  }

  function clearPreviewUrl() {
    if (activePreviewUrl) {
      URL.revokeObjectURL(activePreviewUrl);
      activePreviewUrl = null;
    }
  }

  function el(tag, className, text) {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined && text !== null) node.textContent = String(text);
    return node;
  }

  function addRow(table, label, valueNode) {
    const tr = document.createElement('tr');
    const th = document.createElement('th');
    th.scope = 'row';
    th.textContent = label;
    const td = document.createElement('td');
    if (typeof valueNode === 'string' || typeof valueNode === 'number') {
      td.textContent = String(valueNode);
    } else if (valueNode) {
      td.appendChild(valueNode);
    }
    tr.appendChild(th);
    tr.appendChild(td);
    table.appendChild(tr);
  }

  function badge(kind, text) {
    return el('span', `badge ${kind}`, text);
  }

  function codeEl(text) {
    return el('code', '', text);
  }

  function statusMeta(status) {
    switch (status) {
      case 'VERIFIED_EXACT': return { cls: 'ok', icon: '✓', title: t('s_exact'), desc: t('s_exact_desc') };
      case 'VERIFIED_PERCEPTUAL_COPY': return { cls: 'warn', icon: '≈', title: t('s_perceptual'), desc: t('s_perceptual_desc') };
      case 'VERIFIED_UNTRUSTED_KEY': return { cls: 'info', icon: 'i', title: t('s_untrusted'), desc: t('s_untrusted_desc') };
      case 'KEY_REVOKED': return { cls: 'err', icon: '✕', title: t('s_revoked'), desc: t('s_revoked_desc') };
      case 'INVALID_SIGNATURE': return { cls: 'err', icon: '✕', title: t('s_invalid_sig'), desc: t('s_invalid_sig_desc') };
      case 'INVALID_RECEIPT': return { cls: 'err', icon: '✕', title: t('s_invalid_receipt'), desc: t('s_invalid_receipt_desc') };
      case 'TAMPERED_CONTENT': return { cls: 'err', icon: '✕', title: t('s_tampered'), desc: t('s_tampered_desc') };
      case 'NO_PROOF_FOUND': return { cls: 'warn', icon: '!', title: t('s_no_proof'), desc: t('s_no_proof_desc') };
      default: return { cls: 'err', icon: '✕', title: t('s_invalid_fmt'), desc: t('s_invalid_fmt_desc') };
    }
  }

  function boolBadge(val) {
    if (val === true) return badge('ok', t('ok_word'));
    if (val === false) return badge('err', t('err_word'));
    return el('span', '', '—');
  }

  async function decodeCopyViaCanvas(file) {
    if (!file || (!file.type.startsWith('image/jpeg') && !file.type.startsWith('image/webp') &&
        !/\.(jpe?g|webp)$/i.test(file.name))) {
      return null;
    }
    if (typeof createImageBitmap !== 'function') return null;
    let bmp;
    try {
      bmp = await createImageBitmap(file);
      const canvas = document.createElement('canvas');
      canvas.width = bmp.width;
      canvas.height = bmp.height;
      const ctx = canvas.getContext('2d');
      ctx.drawImage(bmp, 0, 0);
      const img = ctx.getImageData(0, 0, bmp.width, bmp.height);
      return {
        format: file.type.includes('webp') ? 'webp' : 'jpeg',
        width: bmp.width,
        height: bmp.height,
        channels: 4,
        pixels: img.data,
      };
    } catch (_) {
      return null;
    } finally {
      if (bmp && bmp.close) bmp.close();
    }
  }

  function formatDurationMs(ms) {
    const num = Number(ms || 0);
    if (!Number.isFinite(num) || num <= 0) return '0 s';
    const sec = Math.floor(num / 1000);
    const h = Math.floor(sec / 3600);
    const m = Math.floor((sec % 3600) / 60);
    const s = sec % 60;
    if (h > 0) return `${h} h ${m} min ${s} s`;
    if (m > 0) return `${m} min ${s} s`;
    return `${s} s`;
  }

  function renderResult(res, mainFile) {
    const container = document.getElementById('results');
    container.textContent = '';

    const meta = statusMeta(res.status);
    const box = el('div', `status-box ${meta.cls}`);
    box.appendChild(el('p', 'status-title', `${meta.icon} ${meta.title}`));
    box.appendChild(el('p', 'status-desc', res.reason ? `${meta.desc} (${res.reason})` : meta.desc));
    container.appendChild(box);

    clearPreviewUrl();
    if (!res.manifest) return;

    const grid = el('div', 'res-grid');
    const m = res.manifest;
    const art = m.artifact || {};
    const ren = m.render || {};
    const ph = ren.perceptual_hashes || {};
    const jr = m.journal || {};
    const ss = m.session_stats || {};
    const ii = ss.input_integrity || {};
    const kin = ss.kinematics || {};
    const dis = m.provenance_disclosures || {};
    const c2 = m.c2pa_aligned || {};
    const utc = m.declarative_utc || {};

    if (mainFile && /^image\//i.test(mainFile.type || '')) {
      clearPreviewUrl();
      activePreviewUrl = URL.createObjectURL(mainFile);
      const pCard = el('article', 'ver-card');
      pCard.appendChild(el('h2', '', t('sec_preview')));
      const img = el('img', 'preview-img');
      img.src = activePreviewUrl;
      img.alt = mainFile.name;
      pCard.appendChild(img);
      grid.appendChild(pCard);
    }

    const cCard = el('article', 'ver-card');
    cCard.appendChild(el('h2', '', t('sec_crypto')));
    const ct = el('table', 'kv-table');
    addRow(ct, t('k_status'), badge(meta.cls === 'err' ? 'err' : meta.cls === 'ok' ? 'ok' : 'warn', res.status));
    addRow(ct, t('k_format'), `${(res.mainInfo && res.mainInfo.format) || art.format || '—'} (${res.envelopeSource || '—'})`);
    addRow(ct, t('k_doc_id'), codeEl(m.document_id || '—'));
    addRow(ct, t('k_genesis'), m.genesis_mode || '—');
    addRow(ct, t('k_sig'), boolBadge(res.checks.signatureValid));
    if (res.checks.artifactMatch !== null) addRow(ct, t('k_artifact'), boolBadge(res.checks.artifactMatch));
    if (res.checks.pixelsMatch !== null) addRow(ct, t('k_pixels'), boolBadge(res.checks.pixelsMatch));
    if (res.checks.oraMatch !== null) addRow(ct, t('k_ora'), boolBadge(res.checks.oraMatch));
    addRow(ct, t('k_chain'), codeEl(jr.chain_head_sha256 || '—'));
    if (res.checks.phashDist !== null || res.checks.dhashDist !== null) {
      addRow(ct, t('k_phash'), `${res.checks.phashDist ?? '—'} / ${res.checks.dhashDist ?? '—'} (<= ${DEFAULT_PHASH_MAX_DIST} / ${DEFAULT_DHASH_MAX_DIST})`);
    }
    if (ph.iscc_style_visual_id) addRow(ct, t('k_soft_binding'), codeEl(ph.iscc_style_visual_id));
    if (res.mainInfo && res.mainInfo.xmpText) {
      addRow(ct, t('k_xmp'), badge('ok', t('present_word')));
    }
    cCard.appendChild(ct);
    grid.appendChild(cCard);

    const kCard = el('article', 'ver-card');
    kCard.appendChild(el('h2', '', t('sec_key')));
    const kt = el('table', 'kv-table');
    if (res.trust.masterShortId) {
      addRow(kt, t('k_artist_id'), codeEl(res.trust.masterShortId));
      addRow(kt, t('k_device_seal'), codeEl(res.trust.shortId || '—'));
    } else {
      addRow(kt, t('k_short_id'), codeEl(res.trust.shortId || '—'));
    }
    addRow(kt, t('k_fp'), codeEl(res.keyFingerprintSha256));
    addRow(kt, t('k_backing'), res.keyBacking);
    const trustText = res.trust.revoked
      ? t('trust_card_revoked')
      : res.trust.status === 'match'
        ? t('trust_match')
        : res.trust.status === 'mismatch'
          ? t('trust_mismatch')
          : res.trust.status === 'card_rotated'
            ? `${t('trust_card_rotated')} (${res.trust.rotatedFrom})`
            : res.trust.status === 'card_ok'
              ? t('trust_card_ok')
              : t('trust_none');
    addRow(kt, t('k_trust'), res.trust.artistLabel ? `${trustText} — ${res.trust.artistLabel}` : trustText);
    addRow(kt, t('k_attestation'), res.attestationCount > 0 ? `${t('present_word')} (${res.attestationCount})` : t('absent_word'));
    kCard.appendChild(kt);
    grid.appendChild(kCard);

    const sCard = el('article', 'ver-card');
    sCard.appendChild(el('h2', '', t('sec_session')));
    const st = el('table', 'kv-table');
    addRow(st, t('k_strokes'), `${ss.stroke_count ?? 0} (${ss.cancelled_stroke_count ?? 0})`);
    addRow(st, t('k_samples'), `${ss.total_sample_count ?? 0} (${ss.samples_with_hardware_pressure ?? 0} / ${ss.samples_with_tilt ?? 0})`);
    addRow(st, t('k_duration'), formatDurationMs(ss.active_draw_duration_ms));
    addRow(
      st,
      t('k_integrity'),
      `verified=${ii.os_verified_event_count ?? 0}, a11y=${ii.accessibility_generated_count ?? 0}, obscured=${ii.obscured_window_count ?? 0}`,
    );
    if (Object.keys(kin).length > 0) {
      addRow(
        st,
        t('k_kinematics'),
        `P=${kin.pressure_mean_milli ?? 0}±${kin.pressure_stddev_milli ?? 0}‰, v=${kin.speed_mean_px_s ?? 0}±${kin.speed_stddev_px_s ?? 0} px/s, pause p50/p90=${kin.pause_p50_ms ?? 0}/${kin.pause_p90_ms ?? 0} ms, cancel=${kin.cancelled_rate_bps ?? 0} bps`,
      );
    }
    const impCount = dis.import_record_count ?? (Array.isArray(dis.import_record_seqs) ? dis.import_record_seqs.length : 0);
    addRow(
      st,
      t('k_disclosures'),
      `imports=${impCount}, fork=${dis.fork_layer_count ?? 0}, text=${dis.text_record_count ?? 0}, sel_undo=${dis.selective_undo_count ?? 0}`,
    );
    sCard.appendChild(st);
    sCard.appendChild(el('p', 'field-hint', t('k_integrity_note')));
    grid.appendChild(sCard);

    if (c2 && Object.keys(c2).length > 0) {
      const c2Card = el('article', 'ver-card');
      c2Card.appendChild(el('h2', '', t('sec_c2pa')));
      const c2t = el('table', 'kv-table');
      addRow(c2t, 'spec_reference', c2.spec_reference || '—');
      addRow(c2t, 'digital_source_type', codeEl(c2.digital_source_type || '—'));
      if (c2.soft_binding && c2.soft_binding.value) {
        addRow(c2t, 'soft_binding', codeEl(`${c2.soft_binding.value} (${c2.soft_binding.iso_ref || ''})`));
      }
      c2Card.appendChild(c2t);
      grid.appendChild(c2Card);
    }

    const tCard = el('article', 'ver-card');
    tCard.appendChild(el('h2', '', t('sec_timestamps')));
    const tt = el('table', 'kv-table');
    addRow(tt, t('k_created'), utc.created_utc || '—');
    addRow(tt, t('k_sealed'), utc.sealed_utc || '—');
    if (res.receipts.length === 0) {
      addRow(tt, t('k_receipts'), t('absent_word'));
    } else {
      for (const r of res.receipts) {
        const txt = `${r.kind} (${r.source}): ${r.valid ? t('ok_word') : t('err_word')}${r.genTime ? ' · ' + r.genTime : ''}`;
        addRow(tt, t('k_receipts'), badge(r.valid ? 'ok' : 'err', txt));
      }
    }
    tCard.appendChild(tt);
    grid.appendChild(tCard);

    const rCard = el('article', 'ver-card full');
    rCard.appendChild(el('h2', '', t('sec_replay')));
    const fname = mainFile ? mainFile.name : 'artwork.esqproof';
    rCard.appendChild(el('p', 'field-hint', t('k_replay_cmd')));
    rCard.appendChild(el('pre', '', `./esquisse-verify "${fname}"`));
    grid.appendChild(rCard);

    container.appendChild(grid);
  }

  async function readFileBytes(file) {
    if (!file) return null;
    return new Uint8Array(await file.arrayBuffer());
  }

  function updateMainFileInfo(file) {
    const info = document.getElementById('main-file-info');
    info.textContent = '';
    if (file) {
      info.appendChild(el('li', '', `${t('file_selected')}: ${file.name} (${file.size} ${t('bytes_unit')})`));
    }
  }

  async function runVerification() {
    const mainInput = document.getElementById('input-main');
    const compInput = document.getElementById('input-companion');
    const keyInput = document.getElementById('input-keyfile');
    const fpInput = document.getElementById('input-fingerprint');
    const receiptInput = document.getElementById('input-receipt');
    const container = document.getElementById('results');

    const mainFile = mainInput.files && mainInput.files[0] ? mainInput.files[0] : null;
    const compFile = compInput.files && compInput.files[0] ? compInput.files[0] : null;
    const keyFile = keyInput.files && keyInput.files[0] ? keyInput.files[0] : null;
    const receiptFile = receiptInput.files && receiptInput.files[0] ? receiptInput.files[0] : null;

    if (!mainFile && !compFile) {
      container.textContent = '';
      const box = el('div', 'status-box warn');
      box.appendChild(el('p', 'status-desc', t('no_file')));
      container.appendChild(box);
      return;
    }

    try {
      const [mainBytes, companionBytes, keyBytes, receiptBytes, copyPixels] = await Promise.all([
        readFileBytes(mainFile),
        readFileBytes(compFile),
        readFileBytes(keyFile),
        readFileBytes(receiptFile),
        decodeCopyViaCanvas(mainFile),
      ]);
      const result = await verifyBundle({
        mainBytes,
        mainName: mainFile ? mainFile.name : '',
        companionBytes,
        keyCardText: keyBytes ? TEXT_DEC.decode(keyBytes) : null,
        expectedFingerprint: fpInput.value || '',
        externalReceiptBytes: receiptBytes,
        copyPixels,
      });
      renderResult(result, mainFile);
    } catch (err) {
      renderResult({ status: 'INVALID_FORMAT', reason: `${t('error_prefix')}: ${err && err.message ? err.message : String(err)}` }, null);
    }
  }

  function clearAll() {
    clearPreviewUrl();
    ['input-main', 'input-companion', 'input-keyfile', 'input-receipt'].forEach((id) => {
      const input = document.getElementById(id);
      if (input) input.value = '';
    });
    const fp = document.getElementById('input-fingerprint');
    if (fp) fp.value = '';
    updateMainFileInfo(null);
    document.getElementById('results').textContent = '';
  }

  document.addEventListener('DOMContentLoaded', () => {
    if (langMode === 'toggle') {
      applyLanguage(currentLang);
      document.querySelectorAll('[data-set-lang]').forEach((btn) => {
        btn.addEventListener('click', () => applyLanguage(btn.getAttribute('data-set-lang')));
      });
    }

    const mainInput = document.getElementById('input-main');
    const dz = document.getElementById('dz-main');
    if (mainInput) {
      mainInput.addEventListener('change', () => {
        updateMainFileInfo(mainInput.files[0] || null);
        runVerification();
      });
    }
    ['input-companion', 'input-keyfile', 'input-receipt'].forEach((id) => {
      const node = document.getElementById(id);
      if (node) node.addEventListener('change', () => runVerification());
    });
    if (dz && mainInput) {
      ['dragenter', 'dragover'].forEach((evt) => {
        dz.addEventListener(evt, (e) => {
          e.preventDefault();
          dz.classList.add('is-drag');
        });
      });
      ['dragleave', 'drop'].forEach((evt) => {
        dz.addEventListener(evt, (e) => {
          e.preventDefault();
          dz.classList.remove('is-drag');
        });
      });
      dz.addEventListener('drop', (e) => {
        if (e.dataTransfer && e.dataTransfer.files && e.dataTransfer.files.length > 0) {
          mainInput.files = e.dataTransfer.files;
          updateMainFileInfo(mainInput.files[0]);
          runVerification();
        }
      });
    }
    const btnVerify = document.getElementById('btn-verify');
    if (btnVerify) btnVerify.addEventListener('click', () => runVerification());
    const btnClear = document.getElementById('btn-clear');
    if (btnClear) btnClear.addEventListener('click', () => clearAll());
  });
})(globalThis);
