package fr.pilmil.esquisse.provenance

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class TrustedKeysAndSignerTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun softwareSignerBuildsVerifiableEnvelopeAndRejectsTamperedManifest() {
        val signer = SoftwareEcdsaP256Signer.generate()
        val manifestBytes = """{"schema":"fr.pilmil.esquisse.proof.v1"}""".toByteArray(Charsets.UTF_8)
        val env = AndroidKeystoreSigner.buildEnvelope(signer, manifestBytes)

        val spki = EcDsaEncoding.base64UrlDecodeOrNull(env.signature.publicKeySpkiB64)!!
        val sig = EcDsaEncoding.base64UrlDecodeOrNull(env.signature.sigB64)!!
        assertEquals(64, sig.size)
        assertTrue(AndroidKeystoreSigner.verifyEs256(spki, sig, ProvenanceDomains.SIGNATURE, manifestBytes))
        assertFalse(AndroidKeystoreSigner.verifyEs256(spki, sig, ProvenanceDomains.SIGNATURE, manifestBytes + byteArrayOf(0x20)))
        assertEquals(env, ProvenanceEnvelope.parseOrNull(env.toJson()))
    }

    @Test
    fun trustedKeysStoreHandlesImportRotationRevocationAndExpectedFingerprint() {
        val store = TrustedKeysStore(File(tempFolder.root, "trusted_keys.json"))
        val oldSigner = SoftwareEcdsaP256Signer.generate()
        val newSigner = SoftwareEcdsaP256Signer.generate()

        // Clé inconnue sans référence
        assertEquals(KeyTrustStatus.NONE, store.evaluateKey(oldSigner.keyFingerprintSha256Hex()).status)

        // Rotation signée K_old -> K_new
        val rotation = AndroidKeystoreSigner.buildSignedRotation(
            oldSigner = oldSigner,
            newPublicKeySpki = newSigner.ensurePublicKeySpki(),
            utcIso = "2026-12-25T19:00:00Z",
        )
        val oldCard = AndroidKeystoreSigner.buildKeyCard(
            signer = oldSigner,
            artistName = "Camille",
            createdUtc = "2026-12-20T10:00:00Z",
            rotation = rotation,
        )
        val imported = store.importKeyCardJson(oldCard.toJson()).getOrThrow()
        assertEquals(newSigner.keyFingerprintSha256Hex(), imported.rotatedToFingerprint)

        // Nouvelle clé reconnue automatiquement par rotation
        val rotEval = store.evaluateKey(newSigner.keyFingerprintSha256Hex())
        assertEquals(KeyTrustStatus.TRUSTED_ROTATED, rotEval.status)
        assertEquals(oldSigner.shortKeyId(), rotEval.rotatedFromShortId)
        assertEquals("Camille", rotEval.artistName)

        // ID court attendu (saisie souple avec minuscules et espaces)
        assertEquals(
            KeyTrustStatus.TRUSTED_EXACT,
            store.evaluateKey(
                newSigner.keyFingerprintSha256Hex(),
                expectedFingerprintOrShortId = newSigner.shortKeyId().lowercase().replace('-', ' '),
            ).status,
        )
        assertEquals(
            KeyTrustStatus.MISMATCH,
            store.evaluateKey(
                newSigner.keyFingerprintSha256Hex(),
                expectedFingerprintOrShortId = oldSigner.shortKeyId(),
            ).status,
        )

        // Révocation signée
        val revocation = AndroidKeystoreSigner.buildSignedRevocation(newSigner, "appareil perdu", "2026-12-25T20:00:00Z")
        val revokedCard = AndroidKeystoreSigner.buildKeyCard(
            signer = newSigner,
            artistName = "Camille",
            revoked = true,
            revocation = revocation,
        )
        assertEquals(
            KeyTrustStatus.REVOKED,
            store.evaluateKey(newSigner.keyFingerprintSha256Hex(), extraKeyCards = listOf(revokedCard)).status,
        )
        store.importKeyCardJson(revokedCard.toJson()).getOrThrow()
        assertEquals(KeyTrustStatus.REVOKED, store.evaluateKey(newSigner.keyFingerprintSha256Hex()).status)
    }

    @Test
    fun importKeyCardRejectsMismatchedFingerprintAndForgedRevocation() {
        val store = TrustedKeysStore(File(tempFolder.root, "trusted_keys.json"))
        val signer = SoftwareEcdsaP256Signer.generate()
        val attacker = SoftwareEcdsaP256Signer.generate()

        val badCard = AndroidKeystoreSigner.buildKeyCard(signer, "Test").copy(
            keyFingerprintSha256 = "f".repeat(64),
        )
        assertTrue(store.importKeyCardJson(badCard.toJson()).isFailure)

        val forgedRev = AndroidKeystoreSigner.buildSignedRevocation(attacker, "fake")
        val cardWithForgedRev = AndroidKeystoreSigner.buildKeyCard(
            signer = signer,
            artistName = "Victim",
            revoked = false,
            revocation = forgedRev,
        )
        val entry = store.importKeyCardJson(cardWithForgedRev.toJson()).getOrThrow()
        assertFalse(entry.revoked)

        val cardRevokedFlagWithBadSig = AndroidKeystoreSigner.buildKeyCard(
            signer = signer,
            artistName = "Victim",
            revoked = true,
            revocation = forgedRev,
        )
        val entryRevoked = store.importKeyCardJson(cardRevokedFlagWithBadSig.toJson()).getOrThrow()
        assertTrue(entryRevoked.revoked)
    }

    @Test
    fun rotationRejectsSubstitutedPublicKey() {
        val store = TrustedKeysStore(File(tempFolder.root, "trusted_keys_rot.json"))
        val oldSigner = SoftwareEcdsaP256Signer.generate()
        val legitNew = SoftwareEcdsaP256Signer.generate()
        val attacker = SoftwareEcdsaP256Signer.generate()

        val legitRotation = AndroidKeystoreSigner.buildSignedRotation(
            oldSigner = oldSigner,
            newPublicKeySpki = legitNew.ensurePublicKeySpki(),
            utcIso = "2026-12-26T00:00:00Z",
        )
        val substitutedRotation = legitRotation.copy(
            newPublicKeySpkiB64 = EcDsaEncoding.base64UrlEncode(attacker.ensurePublicKeySpki()),
        )
        val forgedCard = AndroidKeystoreSigner.buildKeyCard(
            signer = oldSigner,
            artistName = "Alice",
            rotation = substitutedRotation,
        )
        assertEquals(
            null,
            TrustedKeysStore.verifyRotationTargetOnCard(forgedCard, oldSigner.ensurePublicKeySpki()),
        )
        assertEquals(
            KeyTrustStatus.NONE,
            store.evaluateKey(attacker.keyFingerprintSha256Hex(), extraKeyCards = listOf(forgedCard)).status,
        )
    }

    @Test
    fun rotationRejectedWhenOldCardIsRevoked() {
        val store = TrustedKeysStore(File(tempFolder.root, "trusted_keys_rev_rot.json"))
        val oldSigner = SoftwareEcdsaP256Signer.generate()
        val newSigner = SoftwareEcdsaP256Signer.generate()

        val validRotation = AndroidKeystoreSigner.buildSignedRotation(
            oldSigner = oldSigner,
            newPublicKeySpki = newSigner.ensurePublicKeySpki(),
            utcIso = "2026-12-26T00:00:00Z",
        )
        val validRevocation = AndroidKeystoreSigner.buildSignedRevocation(
            signer = oldSigner,
            reason = "compromised",
            utcIso = "2026-12-26T00:01:00Z",
        )
        val revokedOldCard = AndroidKeystoreSigner.buildKeyCard(
            signer = oldSigner,
            artistName = "Alice",
            revoked = true,
            revocation = validRevocation,
            rotation = validRotation,
        )
        assertEquals(
            null,
            TrustedKeysStore.verifyRotationTargetOnCard(revokedOldCard, oldSigner.ensurePublicKeySpki()),
        )
        assertEquals(
            KeyTrustStatus.NONE,
            store.evaluateKey(newSigner.keyFingerprintSha256Hex(), extraKeyCards = listOf(revokedOldCard)).status,
        )
    }
}
