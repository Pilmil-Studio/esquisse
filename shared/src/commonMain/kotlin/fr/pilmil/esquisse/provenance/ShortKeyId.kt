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
            append(symbols, 0, 4)
            append('-')
            append(symbols, 4, 4)
            append('-')
            append(symbols, 8, 4)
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
