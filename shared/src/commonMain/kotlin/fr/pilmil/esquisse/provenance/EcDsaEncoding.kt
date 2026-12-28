package fr.pilmil.esquisse.provenance

/**
 * Encodages cryptographiques purs Kotlin pour la preuve d'authenticité (base64url RFC 4648
 * sans bourrage, conversion DER `Ecdsa-Sig-Value` <-> IEEE P1363 `R || S` sur P-256).
 */
object EcDsaEncoding {

    private const val B64_ALPHABET =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"

    private val B64_DECODE = IntArray(128) { -1 }.apply {
        B64_ALPHABET.forEachIndexed { idx, ch -> this[ch.code] = idx }
    }

    const val P256_COORD_BYTES = 32
    const val P256_IEEE_SIG_BYTES = 64

    fun base64UrlEncode(data: ByteArray): String {
        if (data.isEmpty()) return ""
        val sb = StringBuilder((data.size * 4 + 2) / 3)
        var i = 0
        while (i < data.size) {
            val b0 = data[i].toInt() and 0xff
            val has1 = i + 1 < data.size
            val has2 = i + 2 < data.size
            val b1 = if (has1) data[i + 1].toInt() and 0xff else 0
            val b2 = if (has2) data[i + 2].toInt() and 0xff else 0

            sb.append(B64_ALPHABET[b0 ushr 2])
            sb.append(B64_ALPHABET[((b0 and 0x03) shl 4) or (b1 ushr 4)])
            if (has1) {
                sb.append(B64_ALPHABET[((b1 and 0x0f) shl 2) or (b2 ushr 6)])
            }
            if (has2) {
                sb.append(B64_ALPHABET[b2 and 0x3f])
            }
            i += 3
        }
        return sb.toString()
    }

    fun base64UrlDecodeOrNull(encoded: String): ByteArray? {
        if (encoded.isEmpty()) return ByteArray(0)
        // Refuse le bourrage '=' et les caractères hors alphabet base64url.
        val rem = encoded.length % 4
        if (rem == 1) return null
        val outLen = (encoded.length * 3) / 4
        val out = ByteArray(outLen)
        var inPos = 0
        var outPos = 0
        while (inPos < encoded.length) {
            val c0 = decodeChar(encoded[inPos++]) ?: return null
            val c1 = decodeChar(encoded[inPos++]) ?: return null
            out[outPos++] = ((c0 shl 2) or (c1 ushr 4)).toByte()
            if (inPos < encoded.length) {
                val c2 = decodeChar(encoded[inPos++]) ?: return null
                out[outPos++] = (((c1 and 0x0f) shl 4) or (c2 ushr 2)).toByte()
                if (inPos < encoded.length) {
                    val c3 = decodeChar(encoded[inPos++]) ?: return null
                    out[outPos++] = (((c2 and 0x03) shl 6) or c3).toByte()
                } else if ((c2 and 0x03) != 0) {
                    return null
                }
            } else if ((c1 and 0x0f) != 0) {
                return null
            }
        }
        return out
    }

    private fun decodeChar(ch: Char): Int? {
        val code = ch.code
        if (code >= B64_DECODE.size) return null
        val v = B64_DECODE[code]
        return if (v >= 0) v else null
    }

    fun hexEncode(data: ByteArray): String {
        val hex = "0123456789abcdef"
        val chars = CharArray(data.size * 2)
        for (i in data.indices) {
            val v = data[i].toInt() and 0xff
            chars[i * 2] = hex[v ushr 4]
            chars[i * 2 + 1] = hex[v and 0x0f]
        }
        return chars.concatToString()
    }

    fun hexDecodeOrNull(hex: String): ByteArray? {
        if (hex.length % 2 != 0) return null
        val out = ByteArray(hex.length / 2)
        for (i in out.indices) {
            val hi = hexDigit(hex[i * 2]) ?: return null
            val lo = hexDigit(hex[i * 2 + 1]) ?: return null
            out[i] = ((hi shl 4) or lo).toByte()
        }
        return out
    }

    private fun hexDigit(ch: Char): Int? = when (ch) {
        in '0'..'9' -> ch - '0'
        in 'a'..'f' -> 10 + (ch - 'a')
        in 'A'..'F' -> 10 + (ch - 'A')
        else -> null
    }

    /**
     * Convertit une signature ECDSA P-256 encodée ASN.1 DER (`SEQUENCE { INTEGER r, INTEGER s }`)
     * vers le format fixe IEEE P1363 `R || S` (64 octets). Valide la forme canonique DER.
     */
    fun derToP1363OrNull(der: ByteArray): ByteArray? {
        if (der.size < 8 || der[0] != 0x30.toByte()) return null
        val (seqLen, seqStart) = readDerLength(der, 1) ?: return null
        if (seqStart + seqLen != der.size) return null

        val (rBytes, afterR) = readDerUnsignedInt(der, seqStart) ?: return null
        val (sBytes, afterS) = readDerUnsignedInt(der, afterR) ?: return null
        if (afterS != der.size) return null
        if (rBytes.size > P256_COORD_BYTES || sBytes.size > P256_COORD_BYTES) return null

        val out = ByteArray(P256_IEEE_SIG_BYTES)
        rBytes.copyInto(out, destinationOffset = P256_COORD_BYTES - rBytes.size)
        sBytes.copyInto(out, destinationOffset = P256_IEEE_SIG_BYTES - sBytes.size)
        return out
    }

    /**
     * Convertit une signature IEEE P1363 `R || S` (64 octets) vers ASN.1 DER canonique.
     */
    fun p1363ToDerOrNull(raw: ByteArray): ByteArray? {
        if (raw.size != P256_IEEE_SIG_BYTES) return null
        val rDer = encodeDerUnsignedInt(raw, 0, P256_COORD_BYTES)
        val sDer = encodeDerUnsignedInt(raw, P256_COORD_BYTES, P256_COORD_BYTES)
        val seqLen = rDer.size + sDer.size
        val header = if (seqLen < 0x80) {
            byteArrayOf(0x30, seqLen.toByte())
        } else {
            byteArrayOf(0x30, 0x81.toByte(), seqLen.toByte())
        }
        val out = ByteArray(header.size + seqLen)
        header.copyInto(out, 0)
        rDer.copyInto(out, header.size)
        sDer.copyInto(out, header.size + rDer.size)
        return out
    }

    private fun readDerLength(data: ByteArray, pos: Int): Pair<Int, Int>? {
        if (pos >= data.size) return null
        val first = data[pos].toInt() and 0xff
        if (first < 0x80) {
            return first to (pos + 1)
        }
        if (first == 0x81) {
            if (pos + 1 >= data.size) return null
            val len = data[pos + 1].toInt() and 0xff
            if (len < 0x80) return null
            return len to (pos + 2)
        }
        return null
    }

    private fun readDerUnsignedInt(data: ByteArray, pos: Int): Pair<ByteArray, Int>? {
        if (pos >= data.size || data[pos] != 0x02.toByte()) return null
        val (len, start) = readDerLength(data, pos + 1) ?: return null
        if (len == 0 || start + len > data.size) return null
        val first = data[start].toInt() and 0xff
        // Entier négatif interdit en ECDSA DER.
        if ((first and 0x80) != 0) return null
        // Zéro de tête redondant interdit en DER canonique.
        if (len > 1 && first == 0 && (data[start + 1].toInt() and 0x80) == 0) return null

        val valueStart = if (first == 0 && len > 1) start + 1 else start
        val valueLen = (start + len) - valueStart
        val slice = data.copyOfRange(valueStart, valueStart + valueLen)
        return slice to (start + len)
    }

    private fun encodeDerUnsignedInt(src: ByteArray, offset: Int, length: Int): ByteArray {
        var start = offset
        val end = offset + length
        while (start < end - 1 && src[start] == 0.toByte()) {
            start++
        }
        val needsLeadingZero = (src[start].toInt() and 0x80) != 0
        val valueLen = end - start
        val derLen = valueLen + if (needsLeadingZero) 1 else 0
        val out = ByteArray(2 + derLen)
        out[0] = 0x02
        out[1] = derLen.toByte()
        var dst = 2
        if (needsLeadingZero) {
            out[dst++] = 0x00
        }
        src.copyInto(out, dst, start, end)
        return out
    }
}
