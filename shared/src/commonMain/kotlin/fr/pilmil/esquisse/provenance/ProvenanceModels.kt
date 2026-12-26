package fr.pilmil.esquisse.provenance

import fr.pilmil.esquisse.library.SimpleJson

/** Séparateurs de domaine exacts (octet nul final inclus), communs C++ / Android / iOS / JS. */
object ProvenanceDomains {
    val GENESIS: ByteArray = "ESQUISSE-CHAIN-V1-GENESIS\u0000".encodeToByteArray()
    val RECORD: ByteArray = "ESQUISSE-CHAIN-V1-RECORD\u0000".encodeToByteArray()
    val PIXELS: ByteArray = "ESQUISSE-PIXELS-V1\u0000".encodeToByteArray()
    val SIGNATURE: ByteArray = "ESQUISSE-PROOF-SIG-V1\u0000".encodeToByteArray()
    val KEY_REVOKE: ByteArray = "ESQUISSE-KEY-REVOKE-V1\u0000".encodeToByteArray()
    val KEY_ROTATE: ByteArray = "ESQUISSE-KEY-ROTATE-V1\u0000".encodeToByteArray()
    val ATELIER_KEY: ByteArray = "ESQUISSE-ATELIER-KEY-V1\u0000".encodeToByteArray()
    val P256_PRIV: ByteArray = "P256-PRIV-V1\u0000".encodeToByteArray()
    val DEVICE_CERT: ByteArray = "ESQUISSE-DEVICE-CERT-V1\u0000".encodeToByteArray()
}

/** Drapeaux `input_source_flags` de `STROKE_BEGIN` v9 (bits 0–7). */
object ProvenanceInputFlags {
    const val SOURCE_UNKNOWN: Int = 0
    const val SOURCE_FINGER: Int = 1
    const val SOURCE_STYLUS: Int = 2
    const val SOURCE_STYLUS_ERASER: Int = 3
    const val SOURCE_MOUSE: Int = 4
    const val SOURCE_MASK: Int = 0x07
    const val BIT_HW_PRESSURE: Int = 1 shl 3
    const val BIT_HW_TILT: Int = 1 shl 4
    const val BIT_OS_VERIFIED: Int = 1 shl 5
    const val BIT_ACCESSIBILITY_GENERATED: Int = 1 shl 6
    const val BIT_OBSCURED_WINDOW: Int = 1 shl 7

    fun compose(
        source: Int,
        hasHwPressure: Boolean = false,
        hasHwTilt: Boolean = false,
        osVerified: Boolean = false,
        accessibilityGenerated: Boolean = false,
        obscuredWindow: Boolean = false,
    ): Int {
        var flags = source and SOURCE_MASK
        if (hasHwPressure) flags = flags or BIT_HW_PRESSURE
        if (hasHwTilt) flags = flags or BIT_HW_TILT
        if (osVerified) flags = flags or BIT_OS_VERIFIED
        if (accessibilityGenerated) flags = flags or BIT_ACCESSIBILITY_GENERATED
        if (obscuredWindow) flags = flags or BIT_OBSCURED_WINDOW
        return flags
    }
}

enum class ProvenanceKeyBacking(val wireName: String) {
    STRONGBOX("strongbox"),
    TEE("tee"),
    SECURE_ENCLAVE("secure_enclave"),
    SOFTWARE("software"),
    UNKNOWN("unknown"),
    ;

    companion object {
        fun fromWire(value: String?): ProvenanceKeyBacking =
            entries.firstOrNull { it.wireName == value } ?: UNKNOWN
    }
}

enum class ProvenanceVerdict {
    VERIFIED_FULL,
    VERIFIED_REPLAY_ROUNDING_TOLERANCE,
    VERIFIED_EXACT,
    VERIFIED_PERCEPTUAL_COPY,
    VERIFIED_UNTRUSTED_KEY,
    KEY_REVOKED,
    INVALID_SIGNATURE,
    INVALID_RECEIPT,
    TAMPERED_CONTENT,
    INVALID_FORMAT,
    NO_PROOF_FOUND,
}

data class ProvenanceTimestampEntry(
    val kind: String,
    val receiptB64: String,
    val declaredGenTimeUtc: String = "",
)

data class DeviceSealCertificate(
    val payloadUtf8B64: String,
    val sigB64: String,
)

data class ArtistIdentityProof(
    val masterPublicKeySpkiB64: String,
    val masterFingerprintSha256: String,
    val masterShortId: String,
    val deviceSealCert: DeviceSealCertificate,
)

data class ProvenanceSignature(
    val alg: String = "ES256",
    val sigB64: String,
    val publicKeySpkiB64: String,
    val keyFingerprintSha256: String,
    val keyBacking: ProvenanceKeyBacking,
    val attestationChainPem: List<String> = emptyList(),
    val artistIdentity: ArtistIdentityProof? = null,
)

data class ProvenanceEnvelope(
    val envelopeVersion: Int = 1,
    val manifestUtf8B64: String,
    val manifestSha256: String,
    val signature: ProvenanceSignature,
    val proofDigestSha256: String,
    val externalTimestamps: List<ProvenanceTimestampEntry> = emptyList(),
) {
    fun toJson(pretty: Boolean = false): String {
        val sigMap = linkedMapOf<String, Any?>(
            "alg" to signature.alg,
            "sig_b64" to signature.sigB64,
            "public_key_spki_b64" to signature.publicKeySpkiB64,
            "key_fingerprint_sha256" to signature.keyFingerprintSha256,
            "key_backing" to signature.keyBacking.wireName,
            "attestation_chain_pem" to signature.attestationChainPem,
        )
        val ai = signature.artistIdentity
        if (ai != null) {
            sigMap["artist_identity"] = linkedMapOf<String, Any?>(
                "master_public_key_spki_b64" to ai.masterPublicKeySpkiB64,
                "master_fingerprint_sha256" to ai.masterFingerprintSha256,
                "master_short_id" to ai.masterShortId,
                "device_seal_cert" to linkedMapOf<String, Any?>(
                    "payload_utf8_b64" to ai.deviceSealCert.payloadUtf8B64,
                    "sig_b64" to ai.deviceSealCert.sigB64,
                ),
            )
        }
        val tsList = externalTimestamps.map { ts ->
            linkedMapOf<String, Any?>(
                "kind" to ts.kind,
                "receipt_b64" to ts.receiptB64,
                "declared_gen_time_utc" to ts.declaredGenTimeUtc,
            )
        }
        val root = linkedMapOf<String, Any?>(
            "envelope_version" to envelopeVersion,
            "manifest_utf8_b64" to manifestUtf8B64,
            "manifest_sha256" to manifestSha256,
            "signature" to sigMap,
            "proof_digest_sha256" to proofDigestSha256,
            "external_timestamps" to tsList,
        )
        return if (pretty) SimpleJson.formatObject(root) else SimpleJson.formatCompactObject(root)
    }

    companion object {
        @Suppress("UNCHECKED_CAST")
        fun parseOrNull(json: String): ProvenanceEnvelope? {
            val root = SimpleJson.parseObjectOrNull(json) ?: return null
            val sigMap = root["signature"] as? Map<String, Any?> ?: return null
            val version = (root["envelope_version"] as? Number)?.toInt() ?: 1
            val manifestB64 = root["manifest_utf8_b64"] as? String ?: return null
            val manifestSha = root["manifest_sha256"] as? String ?: return null
            val sigAlg = sigMap["alg"] as? String ?: return null
            val sigB64 = sigMap["sig_b64"] as? String ?: return null
            val spkiB64 = sigMap["public_key_spki_b64"] as? String ?: return null
            val fp = sigMap["key_fingerprint_sha256"] as? String ?: return null
            val backing = ProvenanceKeyBacking.fromWire(sigMap["key_backing"] as? String)
            val attChain = (sigMap["attestation_chain_pem"] as? List<*>)
                ?.mapNotNull { it as? String }
                ?: emptyList()
            val aiMap = sigMap["artist_identity"] as? Map<String, Any?>
            val artistIdentity = if (aiMap != null) {
                val mSpki = aiMap["master_public_key_spki_b64"] as? String
                val mFp = aiMap["master_fingerprint_sha256"] as? String
                val mShort = (aiMap["master_short_id"] as? String)
                    ?: mFp?.let { ShortKeyId.fromFingerprintHex(it) }
                val certMap = aiMap["device_seal_cert"] as? Map<String, Any?>
                val certPayload = certMap?.get("payload_utf8_b64") as? String
                val certSig = certMap?.get("sig_b64") as? String
                if (mSpki != null && mFp != null && mShort != null && certPayload != null && certSig != null) {
                    ArtistIdentityProof(
                        masterPublicKeySpkiB64 = mSpki,
                        masterFingerprintSha256 = mFp,
                        masterShortId = mShort,
                        deviceSealCert = DeviceSealCertificate(certPayload, certSig),
                    )
                } else {
                    null
                }
            } else {
                null
            }
            val proofDigest = root["proof_digest_sha256"] as? String ?: return null
            val tsList = (root["external_timestamps"] as? List<*>)
                ?.mapNotNull { raw ->
                    val m = raw as? Map<String, Any?> ?: return@mapNotNull null
                    val kind = m["kind"] as? String ?: return@mapNotNull null
                    val receipt = m["receipt_b64"] as? String ?: return@mapNotNull null
                    val genTime = m["declared_gen_time_utc"] as? String ?: ""
                    ProvenanceTimestampEntry(kind, receipt, genTime)
                }
                ?: emptyList()
            return ProvenanceEnvelope(
                envelopeVersion = version,
                manifestUtf8B64 = manifestB64,
                manifestSha256 = manifestSha,
                signature = ProvenanceSignature(
                    alg = sigAlg,
                    sigB64 = sigB64,
                    publicKeySpkiB64 = spkiB64,
                    keyFingerprintSha256 = fp,
                    keyBacking = backing,
                    attestationChainPem = attChain,
                    artistIdentity = artistIdentity,
                ),
                proofDigestSha256 = proofDigest,
                externalTimestamps = tsList,
            )
        }
    }
}

data class ProvenanceRevocation(
    val payloadUtf8B64: String,
    val sigB64: String,
)

data class ProvenanceRotation(
    val newPublicKeySpkiB64: String,
    val payloadUtf8B64: String,
    val sigB64: String,
)

data class ProvenanceKeyCard(
    val schema: String = "fr.pilmil.esquisse.key.v1",
    val artistName: String,
    val publicKeySpkiB64: String,
    val keyFingerprintSha256: String,
    val shortId: String,
    val keyBacking: ProvenanceKeyBacking,
    val createdUtc: String = "",
    val revoked: Boolean = false,
    val revocation: ProvenanceRevocation? = null,
    val rotation: ProvenanceRotation? = null,
) {
    fun toJson(pretty: Boolean = true): String {
        val root = linkedMapOf<String, Any?>(
            "schema" to schema,
            "artist_name" to artistName,
            "public_key_spki_b64" to publicKeySpkiB64,
            "key_fingerprint_sha256" to keyFingerprintSha256,
            "short_id" to shortId,
            "key_backing" to keyBacking.wireName,
            "created_utc" to createdUtc,
            "revoked" to revoked,
        )
        if (revocation != null) {
            root["revocation"] = linkedMapOf<String, Any?>(
                "payload_utf8_b64" to revocation.payloadUtf8B64,
                "sig_b64" to revocation.sigB64,
            )
        }
        if (rotation != null) {
            root["rotation"] = linkedMapOf<String, Any?>(
                "new_public_key_spki_b64" to rotation.newPublicKeySpkiB64,
                "payload_utf8_b64" to rotation.payloadUtf8B64,
                "sig_b64" to rotation.sigB64,
            )
        }
        return if (pretty) SimpleJson.formatObject(root) else SimpleJson.formatCompactObject(root)
    }

    companion object {
        @Suppress("UNCHECKED_CAST")
        fun parseOrNull(json: String): ProvenanceKeyCard? {
            val root = SimpleJson.parseObjectOrNull(json) ?: return null
            val spkiB64 = root["public_key_spki_b64"] as? String ?: return null
            val fp = root["key_fingerprint_sha256"] as? String ?: return null
            val shortId = (root["short_id"] as? String)
                ?: ShortKeyId.fromFingerprintHex(fp)
                ?: return null
            val revMap = root["revocation"] as? Map<String, Any?>
            val rev = if (revMap != null) {
                val p = revMap["payload_utf8_b64"] as? String
                val s = revMap["sig_b64"] as? String
                if (p != null && s != null) ProvenanceRevocation(p, s) else null
            } else {
                null
            }
            val rotMap = root["rotation"] as? Map<String, Any?>
            val rot = if (rotMap != null) {
                val np = rotMap["new_public_key_spki_b64"] as? String
                val p = rotMap["payload_utf8_b64"] as? String
                val s = rotMap["sig_b64"] as? String
                if (np != null && p != null && s != null) ProvenanceRotation(np, p, s) else null
            } else {
                null
            }
            return ProvenanceKeyCard(
                schema = (root["schema"] as? String) ?: "fr.pilmil.esquisse.key.v1",
                artistName = (root["artist_name"] as? String) ?: "",
                publicKeySpkiB64 = spkiB64,
                keyFingerprintSha256 = fp,
                shortId = shortId,
                keyBacking = ProvenanceKeyBacking.fromWire(root["key_backing"] as? String),
                createdUtc = (root["created_utc"] as? String) ?: "",
                revoked = (root["revoked"] as? Boolean) ?: false,
                revocation = rev,
                rotation = rot,
            )
        }
    }
}

data class TimestampReceiptInfo(
    val kind: String,
    val valid: Boolean,
    val digestHex: String = "",
    val genTimeUtc: String = "",
    val reason: String = "",
)

data class TrustedKeyEntry(
    val shortId: String,
    val fingerprintSha256: String,
    val artistName: String,
    val publicKeySpkiB64: String,
    val revoked: Boolean = false,
    val rotatedToFingerprint: String? = null,
    val addedUtc: String = "",
)

/** Contrat commun Android Keystore / iOS Secure Enclave (ES256 P-256). */
interface ProvenanceSigner {
    val backing: ProvenanceKeyBacking
    fun ensurePublicKeySpki(): ByteArray
    fun keyFingerprintSha256Hex(): String
    fun shortKeyId(): String
    /** Signe `domainPrefixWithNul || payload` et renvoie 64 octets IEEE P1363 `R || S`. */
    fun signWithDomain(domainPrefixWithNul: ByteArray, payload: ByteArray): ByteArray
    fun signManifestBytes(manifestBytes: ByteArray): ByteArray =
        signWithDomain(ProvenanceDomains.SIGNATURE, manifestBytes)
    fun attestationChainPem(challenge: ByteArray? = null): List<String> = emptyList()
}
