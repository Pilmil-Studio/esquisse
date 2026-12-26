package fr.pilmil.esquisse.provenance

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.security.SecureRandom

class AtelierMasterKeyTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    private fun assetsBip39Dir(): File {
        val candidates = listOf(
            File("src/main/assets/bip39"),
            File("app/src/main/assets/bip39"),
        )
        return candidates.firstOrNull { it.isDirectory }
            ?: error("Dossier assets/bip39 introuvable")
    }

    @Test
    fun creates2LevelIdentityUpdatesArtistNameRestoresAndRevokesLostDeviceWithoutLeakingSecrets() {
        val wordLists = AtelierMasterKey.loadAllWordLists(assetsBip39Dir())
        val identityFile = File(tempFolder.root, "provenance/artist_identity.json")
        val masterKey = AtelierMasterKey(
            identityFile = identityFile,
            wordLists = wordLists,
            secureRandom = SecureRandom(),
            clockUtc = { "2026-12-25T21:00:00Z" },
        )

        val device1 = SoftwareEcdsaP256Signer.generate()
        val created = masterKey.createNewIdentity(
            artistName = "Camille",
            language = Bip39Language.FR,
            deviceSigner = device1,
        )
        assertEquals(12, created.mnemonicWords.size)
        assertEquals("Camille", created.identity.artistName)
        assertEquals(1, created.identity.knownDevices.size)
        assertTrue(created.identity.revokedDevices.isEmpty())

        // Vérifie le certificat 2 niveaux DeviceSealCertificate
        val masterSpki = EcDsaEncoding.base64UrlDecodeOrNull(created.identity.masterPublicKeySpkiB64)!!
        val certPayload = EcDsaEncoding.base64UrlDecodeOrNull(created.identity.deviceSealCert.payloadUtf8B64)!!
        val certSig = EcDsaEncoding.base64UrlDecodeOrNull(created.identity.deviceSealCert.sigB64)!!
        assertTrue(
            AndroidKeystoreSigner.verifyEs256(
                masterSpki,
                certSig,
                ProvenanceDomains.DEVICE_CERT,
                certPayload,
            ),
        )
        val certText = certPayload.toString(Charsets.UTF_8)
        assertTrue(certText.contains(device1.keyFingerprintSha256Hex()))
        assertTrue(certText.contains(created.identity.masterFingerprintSha256))

        // Vérifie qu'aucun mot secret, entropie ou clé privée n'apparaît sur disque ni dans le QR public
        val storedJson = identityFile.readText(Charsets.UTF_8)
        val qrBefore = masterKey.buildQrPayload()!!
        assertFalse(storedJson.contains("entropy"))
        assertFalse(storedJson.contains("private_key"))
        assertFalse(storedJson.contains("mnemonic"))
        for (word in created.mnemonicWords) {
            assertFalse("Mot secret '$word' trouvé dans artist_identity.json", storedJson.contains("\"$word\""))
            assertFalse("Mot secret '$word' trouvé dans QR public", qrBefore.contains(word))
        }
        val parsedQrBefore = QrKeyPayloadCodec.parseOrNull(qrBefore)!!
        assertEquals("Camille", parsedQrBefore.artistName)
        assertEquals(created.identity.masterFingerprintSha256, parsedQrBefore.fingerprintSha256)

        // Mise à jour du nom d'artiste reflétée dans artist_identity.json et QrKeyPayload
        val renamed = masterKey.updateArtistName("Camille Atelier")
        assertEquals("Camille Atelier", renamed.artistName)
        assertEquals("Camille Atelier", masterKey.loadIdentity()!!.artistName)
        val qrAfter = masterKey.buildQrPayload()!!
        assertEquals("Camille Atelier", QrKeyPayloadCodec.parseOrNull(qrAfter)!!.artistName)

        // Restauration sur un second appareil à partir des 12 mots : même clé maître, 2 appareils connus
        val device2 = SoftwareEcdsaP256Signer.generate()
        val restored = masterKey.restoreFromMnemonic(
            rawPhrase = created.mnemonicWords.joinToString(" "),
            artistName = "Camille Atelier",
            language = null,
            deviceSigner = device2,
        ).getOrThrow()
        assertEquals(created.identity.masterFingerprintSha256, restored.masterFingerprintSha256)
        assertEquals(created.identity.masterShortId, restored.masterShortId)
        assertEquals(2, restored.knownDevices.size)

        // Révocation post-perte de device1 à partir des 12 mots décodés
        val decoded = AtelierMasterKey.detectAndDecode12(created.mnemonicWords.joinToString(" "), wordLists)
            as Bip39DecodeResult.Valid
        val revoked = masterKey.revokeLostDevice(
            entropy16 = decoded.entropy,
            lostDeviceFp = device1.keyFingerprintSha256Hex(),
            reason = "Tablette perdue",
            revokedUtc = "2026-12-25T22:00:00Z",
        )
        assertTrue(decoded.entropy.all { it == 0.toByte() })
        assertEquals(1, revoked.revokedDevices.size)
        val revEntry = revoked.revokedDevices.single()
        assertEquals(device1.keyFingerprintSha256Hex(), revEntry.deviceFingerprintSha256)
        val revPayload = EcDsaEncoding.base64UrlDecodeOrNull(revEntry.payloadUtf8B64)!!
        val revSig = EcDsaEncoding.base64UrlDecodeOrNull(revEntry.sigB64)!!
        assertTrue(
            AndroidKeystoreSigner.verifyEs256(
                masterSpki,
                revSig,
                ProvenanceDomains.KEY_REVOKE,
                revPayload,
            ),
        )
        assertTrue(revPayload.toString(Charsets.UTF_8).contains(device1.keyFingerprintSha256Hex()))

        val cardJson = masterKey.buildPublicKeyCardJson()
        assertNotNull(cardJson)
        assertTrue(cardJson!!.contains("revoked_devices"))
        assertTrue(cardJson.contains(device1.keyFingerprintSha256Hex()))
    }
}
