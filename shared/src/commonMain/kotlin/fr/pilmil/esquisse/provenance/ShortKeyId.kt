package fr.pilmil.esquisse.provenance

/**
 * Identifiant court lisible (`ESQ-XXXX-XXXX-XXXX`) dérivé d'une empreinte SHA-256 hexadécimale
 * de clé publique SPKI en Base32 Crockford (sans I, L, O, U pour éviter les confusions visuelles).
 */
object ShortKeyId {

    private const val CROCKFORD = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"
    const val PREFIX = "ESQ-"
    const val BODY_LENGTH = 12
    const val VISUAL_ID_PREFIX = "ESQ-SB1:"

    fun fromFingerprintHex(sha256Hex: String): String? {
        val bytes = EcDsaEncoding.hexDecodeOrNull(sha256Hex.trim()) ?: return null
        if (bytes.size != 32) return null
        // 60 bits de poids fort encodés en 12 symboles Base32 Crockford (3 groupes de 4).
        val symbols = CharArray(BODY_LENGTH)
        var bitBuf = 0
        var bitsInBuf = 0
        var byteIdx = 0
        for (i in 0 until BODY_LENGTH) {
            while (bitsInBuf < 5) {
                bitBuf = (bitBuf shl 8) or (bytes[byteIdx++].toInt() and 0xff)
                bitsInBuf += 8
            }
            bitsInBuf -= 5
            val idx = (bitBuf ushr bitsInBuf) and 0x1f
            symbols[i] = CROCKFORD[idx]
        }
        return buildString(18) {
            append(PREFIX)
            appendRange(symbols, 0, 4)
            append('-')
            appendRange(symbols, 4, 8)
            append('-')
            appendRange(symbols, 8, 12)
        }
    }

    /**
     * Normalise un identifiant court saisi à la main (`esq-...`, espaces, `i/l->1`, `o->0`).
     */
    fun normalizeOrNull(raw: String): String? {
        val cleaned = buildString {
            for (ch in raw.trim().uppercase()) {
                if (ch == '-' || ch == ' ') continue
                append(
                    when (ch) {
                        'I', 'L' -> '1'
                        'O' -> '0'
                        else -> ch
                    },
                )
            }
        }
        val body = if (cleaned.startsWith("ESQ")) cleaned.removePrefix("ESQ") else cleaned
        if (body.length != BODY_LENGTH) return null
        if (body.any { it !in CROCKFORD }) return null
        return "$PREFIX${body.substring(0, 4)}-${body.substring(4, 8)}-${body.substring(8, 12)}"
    }

    /**
     * Formate une empreinte SHA-256 (64 hex) en groupes de 4 caractères majuscules pour copie/lecture.
     */
    fun formatFingerprintGroups(sha256Hex: String): String {
        val normalized = sha256Hex.trim().uppercase()
        if (normalized.length != 64) return normalized
        return normalized.chunked(4).joinToString(" ")
    }

    fun formatSoftBindingId(phashHex: String, dhashHex: String): String =
        "$VISUAL_ID_PREFIX${phashHex.lowercase()}:${dhashHex.lowercase()}"

    fun parseHex64OrNull(hex: String): ULong? {
        val clean = hex.trim()
        if (clean.length != 16) return null
        return clean.toULongOrNull(16)
    }

    fun hammingDistance(a: ULong, b: ULong): Int = (a xor b).countOneBits()
}

/**
 * Contenu public d'un QR Code de clé d'artiste (`ESQKEY1|id=...|fp=...|name=...`).
 * Ne contient JAMAIS les 12 mots de reprise ni aucune clé privée.
 */
data class QrKeyPayload(
    val shortId: String,
    val fingerprintSha256: String,
    val artistName: String = "",
)

object QrKeyPayloadCodec {
    const val PREFIX = "ESQKEY1|"
    private const val HEX_DIGITS = "0123456789ABCDEF"

    fun encode(fingerprintSha256: String, artistName: String = ""): String? {
        val fp = fingerprintSha256.trim().lowercase()
        val fpBytes = EcDsaEncoding.hexDecodeOrNull(fp) ?: return null
        if (fpBytes.size != 32) return null
        val shortId = ShortKeyId.fromFingerprintHex(fp) ?: return null
        val base = "${PREFIX}id=$shortId|fp=$fp"
        val cleanName = artistName.trim()
        if (cleanName.isEmpty()) return base

        val maxTotal = OfflineQrCode.maxByteCapacity(10)
        val namePrefix = "$base|name="
        val budget = maxTotal - namePrefix.length
        if (budget <= 0) return base

        val encodedName = StringBuilder()
        var idx = 0
        while (idx < cleanName.length) {
            val ch = cleanName[idx]
            val unitEnd = if (ch.isHighSurrogate() && idx + 1 < cleanName.length && cleanName[idx + 1].isLowSurrogate()) {
                idx + 2
            } else {
                idx + 1
            }
            val piece = percentEncodeUtf8(cleanName.substring(idx, unitEnd))
            if (encodedName.length + piece.length > budget) break
            encodedName.append(piece)
            idx = unitEnd
        }
        return if (encodedName.isEmpty()) base else "$namePrefix$encodedName"
    }

    fun parseOrNull(raw: String): QrKeyPayload? {
        val trimmed = raw.trim()
        if (!trimmed.startsWith(PREFIX)) return null
        val parts = trimmed.removePrefix(PREFIX).split('|')
        var idRaw: String? = null
        var fpRaw: String? = null
        var nameRaw: String? = null
        for (part in parts) {
            val eq = part.indexOf('=')
            if (eq <= 0) return null
            val key = part.substring(0, eq)
            val value = part.substring(eq + 1)
            when (key) {
                "id" -> idRaw = value
                "fp" -> fpRaw = value
                "name" -> nameRaw = value
                else -> return null
            }
        }
        val fp = fpRaw?.trim()?.lowercase() ?: return null
        val fpBytes = EcDsaEncoding.hexDecodeOrNull(fp) ?: return null
        if (fpBytes.size != 32) return null
        val derivedId = ShortKeyId.fromFingerprintHex(fp) ?: return null
        if (idRaw != null) {
            val normId = ShortKeyId.normalizeOrNull(idRaw) ?: return null
            if (normId != derivedId) return null
        }
        val decodedName = if (nameRaw != null) {
            percentDecodeUtf8OrNull(nameRaw)?.trim() ?: return null
        } else {
            ""
        }
        return QrKeyPayload(
            shortId = derivedId,
            fingerprintSha256 = fp,
            artistName = decodedName,
        )
    }

    private fun percentEncodeUtf8(text: String): String {
        val bytes = text.encodeToByteArray()
        val sb = StringBuilder(bytes.size * 3)
        for (b in bytes) {
            val v = b.toInt() and 0xff
            val isUnreserved = v in 'A'.code..'Z'.code ||
                v in 'a'.code..'z'.code ||
                v in '0'.code..'9'.code ||
                v == '-'.code || v == '_'.code || v == '.'.code || v == '~'.code
            if (isUnreserved) {
                sb.append(v.toChar())
            } else {
                sb.append('%')
                sb.append(HEX_DIGITS[v ushr 4])
                sb.append(HEX_DIGITS[v and 0x0f])
            }
        }
        return sb.toString()
    }

    private fun percentDecodeUtf8OrNull(encoded: String): String? {
        val out = ArrayList<Byte>(encoded.length)
        var i = 0
        while (i < encoded.length) {
            val ch = encoded[i]
            if (ch == '%') {
                if (i + 2 >= encoded.length) return null
                val hi = encoded[i + 1].digitToIntOrNull(16) ?: return null
                val lo = encoded[i + 2].digitToIntOrNull(16) ?: return null
                out.add(((hi shl 4) or lo).toByte())
                i += 3
            } else {
                val c = ch.code
                if (c > 0x7f) return null
                out.add(c.toByte())
                i++
            }
        }
        return try {
            out.toByteArray().decodeToString(throwOnInvalidSequence = true)
        } catch (_: Exception) {
            null
        }
    }
}
