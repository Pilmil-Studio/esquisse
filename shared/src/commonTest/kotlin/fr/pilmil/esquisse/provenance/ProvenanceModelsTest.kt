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
}
