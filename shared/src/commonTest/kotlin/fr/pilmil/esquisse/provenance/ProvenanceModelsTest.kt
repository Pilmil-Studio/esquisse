package fr.pilmil.esquisse.provenance

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertTrue

class ProvenanceModelsTest {

    @Test
    fun domainSeparatorsHaveExactNulTerminatedLengths() {
        assertEquals(26, ProvenanceDomains.GENESIS.size)
        assertEquals(25, ProvenanceDomains.RECORD.size)
        assertEquals(19, ProvenanceDomains.PIXELS.size)
        assertEquals(22, ProvenanceDomains.SIGNATURE.size)
        assertEquals(0.toByte(), ProvenanceDomains.GENESIS.last())
        assertEquals(0.toByte(), ProvenanceDomains.RECORD.last())
        assertEquals(0.toByte(), ProvenanceDomains.PIXELS.last())
        assertEquals(0.toByte(), ProvenanceDomains.SIGNATURE.last())
        assertEquals(0.toByte(), ProvenanceDomains.KEY_REVOKE.last())
        assertEquals(0.toByte(), ProvenanceDomains.KEY_ROTATE.last())
        assertEquals(0.toByte(), ProvenanceDomains.ATELIER_KEY.last())
        assertEquals(0.toByte(), ProvenanceDomains.P256_PRIV.last())
        assertEquals(0.toByte(), ProvenanceDomains.DEVICE_CERT.last())
    }

    @Test
    fun inputFlagsComposeExpectedBitsWithoutClobberingSource() {
        val flags = ProvenanceInputFlags.compose(
            source = ProvenanceInputFlags.SOURCE_STYLUS,
            hasHwPressure = true,
            hasHwTilt = false,
            osVerified = true,
            accessibilityGenerated = true,
            obscuredWindow = false,
        )
        assertEquals(ProvenanceInputFlags.SOURCE_STYLUS, flags and ProvenanceInputFlags.SOURCE_MASK)
        assertTrue((flags and ProvenanceInputFlags.BIT_HW_PRESSURE) != 0)
        assertTrue((flags and ProvenanceInputFlags.BIT_HW_TILT) == 0)
        assertTrue((flags and ProvenanceInputFlags.BIT_OS_VERIFIED) != 0)
        assertTrue((flags and ProvenanceInputFlags.BIT_ACCESSIBILITY_GENERATED) != 0)
        assertTrue((flags and ProvenanceInputFlags.BIT_OBSCURED_WINDOW) == 0)
    }

    @Test
    fun envelopeAndKeyCardRoundTripThroughSimpleJson() {
        val env = ProvenanceEnvelope(
            manifestUtf8B64 = "eyJ0ZXN0IjoxfQ",
            manifestSha256 = "a".repeat(64),
            signature = ProvenanceSignature(
                sigB64 = "b".repeat(86),
                publicKeySpkiB64 = "c".repeat(120),
                keyFingerprintSha256 = "d".repeat(64),
                keyBacking = ProvenanceKeyBacking.TEE,
                attestationChainPem = listOf("-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----"),
                artistIdentity = ArtistIdentityProof(
                    masterPublicKeySpkiB64 = "m".repeat(120),
                    masterFingerprintSha256 = "1".repeat(64),
                    masterShortId = "ESQ-0123-4567-89AB",
                    deviceSealCert = DeviceSealCertificate("cGF5bG9hZA", "c2ln"),
                ),
            ),
            proofDigestSha256 = "e".repeat(64),
            externalTimestamps = listOf(
                ProvenanceTimestampEntry("rfc3161", "AAEC", "2026-12-25T19:00:00Z"),
            ),
        )
        val parsedEnv = ProvenanceEnvelope.parseOrNull(env.toJson(pretty = false))
        assertNotNull(parsedEnv)
        assertEquals(env, parsedEnv)

        val fp = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
        val card = ProvenanceKeyCard(
            artistName = "Atelier Test",
            publicKeySpkiB64 = "c".repeat(120),
            keyFingerprintSha256 = fp,
            shortId = ShortKeyId.fromFingerprintHex(fp)!!,
            keyBacking = ProvenanceKeyBacking.STRONGBOX,
            createdUtc = "2026-12-25T19:00:00Z",
            revoked = true,
            revocation = ProvenanceRevocation("cmV2", "c2ln"),
            rotation = ProvenanceRotation("bmV3", "cm90", "c2lnMg"),
        )
        val parsedCard = ProvenanceKeyCard.parseOrNull(card.toJson(pretty = true))
        assertNotNull(parsedCard)
        assertEquals(card, parsedCard)
    }

    @Test
    fun bip39LanguageMapsAllEsquisseLocalesAndEncodesDecodes12Words() {
        assertEquals(Bip39Language.FR, Bip39Language.forLocaleTag("fr-FR"))
        assertEquals(Bip39Language.ES, Bip39Language.forLocaleTag("es"))
        assertEquals(Bip39Language.IT, Bip39Language.forLocaleTag("it-IT"))
        assertEquals(Bip39Language.PT, Bip39Language.forLocaleTag("pt-BR"))
        assertEquals(Bip39Language.JA, Bip39Language.forLocaleTag("ja"))
        assertEquals(Bip39Language.KO, Bip39Language.forLocaleTag("ko-KR"))
        assertEquals(Bip39Language.ZH_HANS, Bip39Language.forLocaleTag("zh-CN"))
        assertEquals(Bip39Language.ZH_HANT, Bip39Language.forLocaleTag("zh-TW"))
        assertEquals(Bip39Language.EN, Bip39Language.forLocaleTag("de-DE"))
        assertEquals(Bip39Language.EN, Bip39Language.forLocaleTag("uk"))

        // Liste synthétique de 2 048 mots uniques + hash factice déterministe (bonne avalanche) pour test commonTest.
        val fakeWords = List(Bip39Mnemonic.WORDLIST_SIZE) { "w$it" }
        val fakeSha: (ByteArray) -> ByteArray = { bytes ->
            var h = 0x811c9dc5u
            for (b in bytes) {
                h = (h xor (b.toUInt() and 0xffu)) * 0x01000193u
            }
            ByteArray(32) { i ->
                var x = h xor (i.toUInt() * 0x9e3779b9u)
                x = x xor (x shr 16)
                x *= 0x7feb352du
                x = x xor (x shr 15)
                (x and 0xffu).toByte()
            }
        }
        val entropy = ByteArray(16) { (it * 13 + 5).toByte() }
        val words = Bip39Mnemonic.encode12(entropy, fakeWords, fakeSha)
        assertEquals(12, words.size)
        val decoded = Bip39Mnemonic.decode12(
            rawPhrase = words.joinToString("\u3000"),
            language = Bip39Language.JA,
            wordList = fakeWords,
            sha256 = fakeSha,
        )
        assertTrue(decoded is Bip39DecodeResult.Valid)
        assertEquals(entropy.toList(), (decoded as Bip39DecodeResult.Valid).entropy.toList())
        val bad = words.toMutableList().apply { this[0] = if (this[0] == "w0") "w1" else "w0" }
        assertTrue(
            Bip39Mnemonic.decode12(bad.joinToString(" "), Bip39Language.JA, fakeWords, fakeSha)
                is Bip39DecodeResult.BadChecksum,
        )
        assertTrue(
            Bip39Mnemonic.decode12("w0 w1 w2", Bip39Language.EN, fakeWords, fakeSha)
                is Bip39DecodeResult.InvalidWordCount,
        )
    }
}
