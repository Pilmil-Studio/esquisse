package fr.pilmil.esquisse.provenance

import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.SimpleJson
import java.io.File

enum class KeyTrustStatus {
    NONE,
    TRUSTED_EXACT,
    TRUSTED_ROTATED,
    MISMATCH,
    REVOKED,
}

data class KeyTrustEvaluation(
    val status: KeyTrustStatus,
    val shortId: String,
    val fingerprintSha256: String,
    val artistName: String? = null,
    val rotatedFromShortId: String? = null,
)

/**
 * Carnet local d'empreintes et fiches de clés de confiance (100 % hors ligne, fichier JSON privé).
 */
class TrustedKeysStore(
    private val storeFile: File,
) {
    fun listEntries(): List<TrustedKeyEntry> {
        if (!storeFile.isFile) return emptyList()
        val text = runCatching { storeFile.readText(Charsets.UTF_8) }.getOrNull() ?: return emptyList()
        val root = SimpleJson.parseObjectOrNull(text) ?: return emptyList()
        val rawList = root["keys"] as? List<*> ?: return emptyList()
        return rawList.mapNotNull { item ->
            @Suppress("UNCHECKED_CAST")
            val m = item as? Map<String, Any?> ?: return@mapNotNull null
            val fp = (m["fingerprint_sha256"] as? String)?.lowercase() ?: return@mapNotNull null
            val spki = (m["public_key_spki_b64"] as? String) ?: ""
            val shortId = (m["short_id"] as? String) ?: ShortKeyId.fromFingerprintHex(fp) ?: return@mapNotNull null
            TrustedKeyEntry(
                shortId = shortId,
                fingerprintSha256 = fp,
                artistName = (m["artist_name"] as? String) ?: "",
                publicKeySpkiB64 = spki,
                revoked = (m["revoked"] as? Boolean) ?: false,
                rotatedToFingerprint = (m["rotated_to_fingerprint"] as? String)?.lowercase(),
                addedUtc = (m["added_utc"] as? String) ?: "",
            )
        }
    }

    fun upsertEntry(entry: TrustedKeyEntry) {
        val current = listEntries().filterNot { it.fingerprintSha256 == entry.fingerprintSha256.lowercase() }
        saveAll(current + entry.copy(fingerprintSha256 = entry.fingerprintSha256.lowercase()))
    }

    fun removeByFingerprint(fingerprintSha256: String) {
        val target = fingerprintSha256.lowercase()
        saveAll(listEntries().filterNot { it.fingerprintSha256 == target })
    }

    /**
     * Importe une fiche `.esqkey.json` après vérification de son empreinte SPKI, d'une éventuelle
     * révocation signée et d'une éventuelle rotation signée.
     */
    fun importKeyCardJson(json: String, addedUtc: String = AndroidKeystoreSigner.currentUtcIso()): Result<TrustedKeyEntry> {
        val card = ProvenanceKeyCard.parseOrNull(json)
            ?: return Result.failure(IllegalArgumentException("Fiche de clé invalide"))
        val spki = EcDsaEncoding.base64UrlDecodeOrNull(card.publicKeySpkiB64)
            ?: return Result.failure(IllegalArgumentException("Clé publique SPKI invalide"))
        val actualFp = AndroidKeystoreSigner.sha256Hex(spki)
        if (!actualFp.equals(card.keyFingerprintSha256, ignoreCase = true)) {
            return Result.failure(IllegalArgumentException("Empreinte SPKI incohérente"))
        }

        val verifiedRevoked = verifyRevocationOnCard(card, spki)
        val verifiedRotatedFp = verifyRotationTargetOnCard(card, spki)
        val entry = TrustedKeyEntry(
            shortId = ShortKeyId.fromFingerprintHex(actualFp) ?: card.shortId,
            fingerprintSha256 = actualFp,
            artistName = card.artistName,
            publicKeySpkiB64 = card.publicKeySpkiB64,
            revoked = verifiedRevoked,
            rotatedToFingerprint = verifiedRotatedFp,
            addedUtc = addedUtc,
        )
        upsertEntry(entry)
        return Result.success(entry)
    }

    fun evaluateKey(
        fingerprintSha256: String,
        expectedFingerprintOrShortId: String? = null,
        extraKeyCards: List<ProvenanceKeyCard> = emptyList(),
    ): KeyTrustEvaluation {
        val fp = fingerprintSha256.lowercase()
        val shortId = ShortKeyId.fromFingerprintHex(fp) ?: "ESQ-0000-0000-0000"
        val entries = listEntries()

        // 1. Vérifie d'abord toute révocation signée (carnet local ou fiches fournies).
        for (card in extraKeyCards) {
            val spki = EcDsaEncoding.base64UrlDecodeOrNull(card.publicKeySpkiB64) ?: continue
            val cardFp = AndroidKeystoreSigner.sha256Hex(spki)
            if (cardFp == fp && verifyRevocationOnCard(card, spki)) {
                return KeyTrustEvaluation(KeyTrustStatus.REVOKED, shortId, fp, card.artistName.ifBlank { null })
            }
        }
        val localMatch = entries.firstOrNull { it.fingerprintSha256 == fp }
        if (localMatch?.revoked == true) {
            return KeyTrustEvaluation(KeyTrustStatus.REVOKED, shortId, fp, localMatch.artistName.ifBlank { null })
        }

        // 2. Comparaison explicite avec l'empreinte ou l'ID court saisi par l'utilisateur.
        if (!expectedFingerprintOrShortId.isNullOrBlank()) {
            val clean = expectedFingerprintOrShortId.trim()
            val normShort = ShortKeyId.normalizeOrNull(clean)
            val matched = if (normShort != null) {
                normShort == shortId
            } else {
                val cleanHex = clean.replace(Regex("\\s+"), "").lowercase()
                cleanHex.length == 64 && cleanHex == fp
            }
            return KeyTrustEvaluation(
                status = if (matched) KeyTrustStatus.TRUSTED_EXACT else KeyTrustStatus.MISMATCH,
                shortId = shortId,
                fingerprintSha256 = fp,
                artistName = localMatch?.artistName?.ifBlank { null },
            )
        }

        // 3. Correspondance directe dans le carnet local.
        if (localMatch != null) {
            return KeyTrustEvaluation(
                status = KeyTrustStatus.TRUSTED_EXACT,
                shortId = shortId,
                fingerprintSha256 = fp,
                artistName = localMatch.artistName.ifBlank { null },
            )
        }

        // 4. Rotation signée depuis une ancienne clé de confiance.
        val rotatedFromLocal = entries.firstOrNull { it.rotatedToFingerprint == fp && !it.revoked }
        if (rotatedFromLocal != null) {
            return KeyTrustEvaluation(
                status = KeyTrustStatus.TRUSTED_ROTATED,
                shortId = shortId,
                fingerprintSha256 = fp,
                artistName = rotatedFromLocal.artistName.ifBlank { null },
                rotatedFromShortId = rotatedFromLocal.shortId,
            )
        }
        for (card in extraKeyCards) {
            val spki = EcDsaEncoding.base64UrlDecodeOrNull(card.publicKeySpkiB64) ?: continue
            val targetFp = verifyRotationTargetOnCard(card, spki)
            if (targetFp == fp) {
                val oldFp = AndroidKeystoreSigner.sha256Hex(spki)
                return KeyTrustEvaluation(
                    status = KeyTrustStatus.TRUSTED_ROTATED,
                    shortId = shortId,
                    fingerprintSha256 = fp,
                    artistName = card.artistName.ifBlank { null },
                    rotatedFromShortId = ShortKeyId.fromFingerprintHex(oldFp),
                )
            }
        }

        return KeyTrustEvaluation(KeyTrustStatus.NONE, shortId, fp)
    }

    private fun saveAll(entries: List<TrustedKeyEntry>) {
        val json = SimpleJson.formatObject(
            linkedMapOf(
                "schema" to "fr.pilmil.esquisse.trusted-keys.v1",
                "keys" to entries.map { e ->
                    linkedMapOf<String, Any?>(
                        "short_id" to e.shortId,
                        "fingerprint_sha256" to e.fingerprintSha256,
                        "artist_name" to e.artistName,
                        "public_key_spki_b64" to e.publicKeySpkiB64,
                        "revoked" to e.revoked,
                        "rotated_to_fingerprint" to e.rotatedToFingerprint,
                        "added_utc" to e.addedUtc,
                    )
                },
            ),
        )
        LibraryRepository.atomicWriteBytes(storeFile, json.toByteArray(Charsets.UTF_8))
    }

    companion object {
        fun verifyRevocationOnCard(card: ProvenanceKeyCard, spkiBytes: ByteArray): Boolean {
            if (card.revoked) return true
            val rev = card.revocation ?: return false
            val payload = EcDsaEncoding.base64UrlDecodeOrNull(rev.payloadUtf8B64) ?: return false
            val sig = EcDsaEncoding.base64UrlDecodeOrNull(rev.sigB64) ?: return false
            return AndroidKeystoreSigner.verifyEs256(spkiBytes, sig, ProvenanceDomains.KEY_REVOKE, payload)
        }

        fun rotationPayloadBindsNewKey(payloadBytes: ByteArray, oldFpHex: String, newFpHex: String): Boolean {
            val oldNorm = oldFpHex.lowercase()
            val newNorm = newFpHex.lowercase()
            val text = payloadBytes.toString(Charsets.UTF_8).trim()
            val obj = SimpleJson.parseObjectOrNull(text)
            if (obj != null) {
                val declaredNew = ((obj["new_fingerprint_sha256"] as? String)
                    ?: (obj["new_key_fingerprint_sha256"] as? String))
                    ?.lowercase()
                if (declaredNew != newNorm) return false
                val declaredOld = (obj["old_fingerprint_sha256"] as? String)?.lowercase()
                return declaredOld == null || declaredOld == oldNorm
            }
            val parts = text.lowercase().split(':')
            if (parts.firstOrNull() != "rotate") return false
            return (parts.getOrNull(1) == oldNorm && parts.getOrNull(2) == newNorm) ||
                parts.getOrNull(1) == newNorm
        }

        fun verifyRotationTargetOnCard(card: ProvenanceKeyCard, oldSpkiBytes: ByteArray): String? {
            if (verifyRevocationOnCard(card, oldSpkiBytes)) return null
            val rot = card.rotation ?: return null
            val newSpki = EcDsaEncoding.base64UrlDecodeOrNull(rot.newPublicKeySpkiB64) ?: return null
            val payload = EcDsaEncoding.base64UrlDecodeOrNull(rot.payloadUtf8B64) ?: return null
            val sig = EcDsaEncoding.base64UrlDecodeOrNull(rot.sigB64) ?: return null
            val ok = AndroidKeystoreSigner.verifyEs256(oldSpkiBytes, sig, ProvenanceDomains.KEY_ROTATE, payload)
            if (!ok) return null
            val oldFp = AndroidKeystoreSigner.sha256Hex(oldSpkiBytes)
            val newFp = AndroidKeystoreSigner.sha256Hex(newSpki)
            return if (rotationPayloadBindsNewKey(payload, oldFp, newFp)) newFp else null
        }
    }
}
