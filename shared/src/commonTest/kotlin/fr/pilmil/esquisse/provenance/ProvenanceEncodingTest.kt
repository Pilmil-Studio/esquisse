package fr.pilmil.esquisse.provenance

import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class ProvenanceEncodingTest {

    @Test
    fun base64UrlRoundTripsAllLengthsAndRejectsPaddingOrInvalidChars() {
        for (len in 0..40) {
            val data = ByteArray(len) { (it * 37 + 13).toByte() }
            val enc = EcDsaEncoding.base64UrlEncode(data)
            assertTrue('=' !in enc && '+' !in enc && '/' !in enc)
            val dec = EcDsaEncoding.base64UrlDecodeOrNull(enc)
            assertNotNull(dec)
            assertContentEquals(data, dec)
        }
        assertNull(EcDsaEncoding.base64UrlDecodeOrNull("ab=="))
        assertNull(EcDsaEncoding.base64UrlDecodeOrNull("a"))
        assertNull(EcDsaEncoding.base64UrlDecodeOrNull("ab+c"))
        assertNull(EcDsaEncoding.base64UrlDecodeOrNull("ab/c"))
    }

    @Test
    fun derAndP1363ConvertBothWaysAndRejectMalformedEncodings() {
        val raw = ByteArray(64) { i ->
            when {
                i == 0 -> 0x81.toByte() // MSB = 1 -> zéro de tête requis en DER
                i == 32 -> 0x00.toByte()
                i == 33 -> 0x42.toByte() // r/s avec zéro de tête IEEE
                else -> (i + 1).toByte()
            }
        }
        val der = EcDsaEncoding.p1363ToDerOrNull(raw)
        assertNotNull(der)
        val back = EcDsaEncoding.derToP1363OrNull(der)
        assertNotNull(back)
        assertContentEquals(raw, back)

        // Longueur incorrecte
        assertNull(EcDsaEncoding.p1363ToDerOrNull(ByteArray(63)))
        // Entier négatif (MSB=1 sans préfixe 0x00)
        assertNull(EcDsaEncoding.derToP1363OrNull(byteArrayOf(0x30, 0x06, 0x02, 0x01, 0x80.toByte(), 0x02, 0x01, 0x01)))
        // Octet excédentaire en fin de séquence
        assertNull(EcDsaEncoding.derToP1363OrNull(der + byteArrayOf(0x00)))
    }

    @Test
    fun shortKeyIdFormatsAndNormalizesCrockfordBase32() {
        val fp = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
        val id = ShortKeyId.fromFingerprintHex(fp)
        assertNotNull(id)
        assertTrue(id.startsWith("ESQ-"))
        assertEquals(18, id.length)
        assertEquals(id, ShortKeyId.normalizeOrNull(id.lowercase().replace('-', ' ')))
        assertEquals(
            "ESQ-0110-2345-6789",
            ShortKeyId.normalizeOrNull("esq o il 0 2345 6789"),
        )
        assertNull(ShortKeyId.fromFingerprintHex("1234"))
        assertNull(ShortKeyId.normalizeOrNull("ESQ-TOO-SHORT"))
        assertEquals(
            "ESQ-SB1:0011223344556677:8899aabbccddeeff",
            ShortKeyId.formatSoftBindingId("0011223344556677", "8899AABBCCDDEEFF"),
        )
        assertEquals(2, ShortKeyId.hammingDistance(0b1010UL, 0b1100UL))
    }

    @Test
    fun qrKeyPayloadEncodesParsesAndFitsInsideOfflineQrCode() {
        val fp = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
        val shortId = ShortKeyId.fromFingerprintHex(fp)!!

        val bare = QrKeyPayloadCodec.encode(fp)
        assertEquals("ESQKEY1|id=$shortId|fp=$fp", bare)
        val parsedBare = QrKeyPayloadCodec.parseOrNull(bare!!)
        assertEquals(QrKeyPayload(shortId, fp, ""), parsedBare)
        assertNotNull(OfflineQrCode.encodeOrNull(bare))
        assertTrue(OfflineQrCode.verifyBlockSyndromes(bare.encodeToByteArray()))

        val fancyName = "Atelier Léa 日本 🎨 | = & test"
        val withName = QrKeyPayloadCodec.encode(fp, fancyName)
        assertNotNull(withName)
        assertTrue(withName.encodeToByteArray().size <= OfflineQrCode.maxByteCapacity(10))
        val parsedName = QrKeyPayloadCodec.parseOrNull(withName)
        assertNotNull(parsedName)
        assertEquals(shortId, parsedName.shortId)
        assertEquals(fp, parsedName.fingerprintSha256)
        assertEquals(fancyName, parsedName.artistName)
        assertNotNull(OfflineQrCode.encodeOrNull(withName))
        assertTrue(OfflineQrCode.verifyBlockSyndromes(withName.encodeToByteArray()))

        val longName = "Élodie🎨".repeat(20)
        val truncated = QrKeyPayloadCodec.encode(fp, longName)
        assertNotNull(truncated)
        assertTrue(truncated.encodeToByteArray().size <= OfflineQrCode.maxByteCapacity(10))
        val parsedTrunc = QrKeyPayloadCodec.parseOrNull(truncated)
        assertNotNull(parsedTrunc)
        assertTrue(parsedTrunc.artistName.isNotEmpty() && longName.startsWith(parsedTrunc.artistName))
        assertNotNull(OfflineQrCode.encodeOrNull(truncated))
        assertTrue(OfflineQrCode.verifyBlockSyndromes(truncated.encodeToByteArray()))

        // Rejets : id incohérent, préfixe absent, percent-encoding invalide.
        assertNull(QrKeyPayloadCodec.parseOrNull("ESQKEY1|id=ESQ-0000-0000-0000|fp=$fp"))
        assertNull(QrKeyPayloadCodec.parseOrNull("id=$shortId|fp=$fp"))
        assertNull(QrKeyPayloadCodec.parseOrNull("ESQKEY1|id=$shortId|fp=$fp|name=%ZZ"))
    }

    @Test
    fun offlineQrCodeBuildsValidStructuralMatricesAcrossVersions() {
        val short = OfflineQrCode.encodeOrNull("ESQ-ABCD-EFGH-JKMN")
        assertNotNull(short)
        assertTrue(short.size == 17 + short.version * 4)
        assertFinderAndTiming(short)

        val v10Payload = "https://esquisse.pilmil.org/verifier.html#key=" + "a".repeat(120)
        val medium = OfflineQrCode.encodeOrNull(v10Payload)
        assertNotNull(medium)
        assertTrue(medium.version in 7..10)
        assertFinderAndTiming(medium)

        // Dépassement de la capacité v10 (213 octets)
        assertNull(OfflineQrCode.encodeOrNull("x".repeat(OfflineQrCode.maxByteCapacity(10) + 1)))

        // Syndromes GF(256) Reed-Solomon nuls sur tous les blocs (versions 1, 2, 5, 7, 8, 10)
        for (len in listOf(10, 22, 70, 110, 140, OfflineQrCode.maxByteCapacity(10))) {
            val payload = ByteArray(len) { (it * 29 + 7).toByte() }
            assertTrue(OfflineQrCode.verifyBlockSyndromes(payload), "Syndrome RS non nul pour len=$len")
        }
    }

    private fun assertFinderAndTiming(qr: QrMatrix) {
        val s = qr.size
        // Coins sombres des trois motifs de positionnement
        assertTrue(qr.isDark(0, 0) && qr.isDark(6, 0) && qr.isDark(0, 6) && qr.isDark(6, 6))
        assertTrue(qr.isDark(s - 1, 0) && qr.isDark(s - 7, 0) && qr.isDark(s - 1, 6))
        assertTrue(qr.isDark(0, s - 1) && qr.isDark(6, s - 1) && qr.isDark(0, s - 7))
        // Centres sombres 3x3
        assertTrue(qr.isDark(3, 3) && qr.isDark(s - 4, 3) && qr.isDark(3, s - 4))
        // Module sombre fixe
        assertTrue(qr.isDark(8, s - 8))
        // Synchronisation alternée
        for (i in 8 until s - 8) {
            assertEquals(i % 2 == 0, qr.isDark(i, 6))
            assertEquals(i % 2 == 0, qr.isDark(6, i))
        }
    }
}
