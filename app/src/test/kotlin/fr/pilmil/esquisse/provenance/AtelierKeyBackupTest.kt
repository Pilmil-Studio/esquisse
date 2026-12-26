package fr.pilmil.esquisse.provenance

import fr.pilmil.core.platform.backup.AndroidBackupVault
import fr.pilmil.core.platform.backup.CorruptedBackupException
import fr.pilmil.core.platform.backup.InvalidPassphraseException
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test

class AtelierKeyBackupTest {

    private val fastVault = AndroidBackupVault(iterations = 1_000)

    @Test
    fun roundTripPreservesEntropyArtistNameLanguageAndCreatedUtcAndWipesSecrets() {
        val backup = AtelierKeyBackup(vault = fastVault)
        val originalEntropy = EcDsaEncoding.hexDecodeOrNull("000102030405060708090a0b0c0d0e0f")!!
        val entropyArg = originalEntropy.copyOf()
        val exportPass = "mot-de-passe-atelier".toCharArray()

        val container = backup.exportEncryptedBackup(
            entropy16 = entropyArg,
            artistName = "Camille Moreau",
            wordlistLang = Bip39Language.FR,
            passphrase = exportPass,
            createdUtc = "2026-12-25T20:00:00Z",
        )

        // Vérifie l'effacement en mémoire après chiffrement
        assertTrue(exportPass.all { it == '\u0000' })
        assertTrue(entropyArg.all { it == 0.toByte() })

        val restorePass = "mot-de-passe-atelier".toCharArray()
        val restored = backup.restoreEncryptedBackup(container, restorePass)
        assertTrue(restorePass.all { it == '\u0000' })
        assertArrayEquals(originalEntropy, restored.entropy16)
        assertEquals("Camille Moreau", restored.artistName)
        assertEquals(Bip39Language.FR, restored.wordlistLang)
        assertEquals("2026-12-25T20:00:00Z", restored.createdUtc)
    }

    @Test(expected = InvalidPassphraseException::class)
    fun rejectsWrongPassphrase() {
        val backup = AtelierKeyBackup(vault = fastVault)
        val container = backup.exportEncryptedBackup(
            entropy16 = ByteArray(16) { it.toByte() },
            artistName = "Test",
            wordlistLang = Bip39Language.EN,
            passphrase = "bon-mot-de-passe".toCharArray(),
            createdUtc = "2026-12-25T20:00:00Z",
        )
        backup.restoreEncryptedBackup(container, "mauvais-mot-de-passe".toCharArray())
    }

    @Test(expected = IllegalArgumentException::class)
    fun rejectsShortPassphraseOnExport() {
        val backup = AtelierKeyBackup(vault = fastVault)
        backup.exportEncryptedBackup(
            entropy16 = ByteArray(16) { 1 },
            artistName = "Test",
            wordlistLang = Bip39Language.EN,
            passphrase = "1234567".toCharArray(),
        )
    }

    @Test(expected = IllegalArgumentException::class)
    fun rejectsShortPassphraseOnRestore() {
        val backup = AtelierKeyBackup(vault = fastVault)
        backup.restoreEncryptedBackup(ByteArray(64), "short".toCharArray())
    }

    @Test(expected = CorruptedBackupException::class)
    fun rejectsCorruptedContainer() {
        val backup = AtelierKeyBackup(vault = fastVault)
        val container = backup.exportEncryptedBackup(
            entropy16 = ByteArray(16) { 2 },
            artistName = "Test",
            wordlistLang = Bip39Language.EN,
            passphrase = "bon-mot-de-passe".toCharArray(),
        )
        container[0] = 0x00
        backup.restoreEncryptedBackup(container, "bon-mot-de-passe".toCharArray())
    }

    @Test(expected = InvalidPassphraseException::class)
    fun rejectsTamperedCiphertextTag() {
        val backup = AtelierKeyBackup(vault = fastVault)
        val container = backup.exportEncryptedBackup(
            entropy16 = ByteArray(16) { 2 },
            artistName = "Test",
            wordlistLang = Bip39Language.EN,
            passphrase = "bon-mot-de-passe".toCharArray(),
        )
        container[container.lastIndex] = (container.last().toInt() xor 0xff).toByte()
        backup.restoreEncryptedBackup(container, "bon-mot-de-passe".toCharArray())
    }

    @Test
    fun recoverySheetPublicQrNeverContainsSecretWords() {
        val words = listOf(
            "abaisser", "abandon", "abdiquer", "abeille",
            "abolir", "aborder", "aboutir", "aboyer",
            "abrasif", "abreuver", "abriter", "abroger",
        )
        val fp = "a".repeat(64)
        val shortId = ShortKeyId.fromFingerprintHex(fp)!!
        val content = RecoverySheetContent(
            artistName = "Atelier Claire",
            masterFingerprintSha256 = fp,
            masterShortId = shortId,
            language = Bip39Language.FR,
            words = words,
            createdUtc = "2026-12-25T20:00:00Z",
        )

        val qrText = content.buildPublicQrContent()
        assertTrue(qrText.startsWith(QrKeyPayloadCodec.PREFIX))
        val parsed = QrKeyPayloadCodec.parseOrNull(qrText)
        assertNotNull(parsed)
        assertEquals(fp, parsed!!.fingerprintSha256)
        assertEquals(shortId, parsed.shortId)
        assertEquals("Atelier Claire", parsed.artistName)
        for (word in words) {
            assertFalse("Le mot secret '$word' ne doit jamais apparaître dans le QR", qrText.contains(word))
        }

        val matrix = content.buildPublicQrMatrix()
        assertTrue(matrix.size >= 21)
    }
}
