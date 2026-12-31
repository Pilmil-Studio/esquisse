package fr.pilmil.esquisse.backup

import fr.pilmil.core.platform.backup.AndroidBackupVault
import fr.pilmil.core.platform.backup.BackupVault
import fr.pilmil.esquisse.color.UserPalette
import fr.pilmil.esquisse.color.UserPalettesStore
import fr.pilmil.esquisse.library.GridType
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.reference.ReferenceState
import fr.pilmil.esquisse.library.PaperTint
import fr.pilmil.esquisse.library.SimpleJson
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.RandomAccessFile
import java.util.Base64

class CarnetBackupVaultTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun legacyArchiveKeepsPalettesAndMalformedPaletteDoesNotPublishCarnet() {
        val repo = LibraryRepository(tempFolder.root)
        val crypto = AndroidBackupVault(iterations = 1_000)
        val vault = CarnetBackupVault(repo, crypto)
        val store = UserPalettesStore(File(tempFolder.root, "palettes.json"))
        val local = store.create("Locale")
        val payload = linkedMapOf<String, Any?>(
            "format" to "esquisse-carnet",
            "version" to 1,
            "carnet" to mapOf("title" to "Test"),
            "files" to emptyList<Any>(),
        )
        fun restore() {
            val archive = crypto.encrypt(SimpleJson.formatCompactObject(payload), "phrase-secrete".toCharArray())
            vault.restoreCarnetFromBytes(archive, "phrase-secrete".toCharArray())
        }
        restore()
        assertEquals(local, store.load())
        val before = repo.listCarnets().map { it.meta.id }
        payload["userPalettes"] = """{"version":1,"palettes":[{"id":"x","name":"Test","colors":[null]}]}"""
        try {
            restore()
            fail("Palette invalide acceptée")
        } catch (_: CarnetBackupException.CorruptedArchiveException) {
            assertEquals(before, repo.listCarnets().map { it.meta.id })
            assertEquals(local, store.load())
        }
    }

    @Test
    fun paletteRestoreKeepsEditsAndDoesNotDuplicateOnSecondImport() {
        val repo = LibraryRepository(tempFolder.root)
        val vault = CarnetBackupVault(repo, AndroidBackupVault(iterations = 1_000))
        val carnet = repo.createCarnet("Test")
        val store = UserPalettesStore(File(tempFolder.root, "palettes.json"))
        val original = UserPalette("id", "Encre", listOf(-123, -1), listOf("a", "b"))
        val edited = original.copy(name = "Modifiée")
        val other = UserPalette("autre", "Vide", emptyList())
        store.save(listOf(original))
        val archive = vault.exportCarnetToBytes(carnet.dir, "phrase-secrete".toCharArray())
        store.save(listOf(edited, other))
        repeat(2) { vault.restoreCarnetFromBytes(archive, "phrase-secrete".toCharArray()) }
        val result = store.load()
        assertEquals(listOf(edited, other), result.take(2))
        assertEquals(original, result.drop(2).single().copy(id = original.id))
        assertNotEquals(original.id, result.last().id)
    }

    @Test
    fun roundTripWithRealAndroidBackupVaultPreservesAllFilesAndCreatesNewCarnet() {
        var now = 10_000L
        val repo = LibraryRepository(tempFolder.root) {
            now += 100L
            now
        }
        val backupVault = CarnetBackupVault(
            repository = repo,
            vault = AndroidBackupVault(iterations = 1_000),
            clockMs = { now },
        )

        val carnet = repo.createCarnet("Croquis Bretagne", coverColorArgb = 0xFFBAC6CF.toInt())
        val sheet = repo.createFeuillet(
            carnetId = carnet.meta.id,
            title = "Phare",
            paperColorArgb = PaperTint.MIST_BLUE.argb,
            gridType = GridType.DOTS,
            widthPx = 1200,
            heightPx = 1920,
        )!!

        val stateBytes = byteArrayOf(10, 20, 30, 40)
        val tilesBytes = byteArrayOf(1, 2, 3, 4, 5, 6)
        val journalBytes = byteArrayOf(7, 8, 9)
        val undoBytes = byteArrayOf(11, 12)
        val thumbBytes = byteArrayOf(-119, 80, 78, 71)
        val assetBytes = byteArrayOf(42, 43, 44, 45)

        File(sheet.dir, "state.bin").writeBytes(stateBytes)
        File(sheet.dir, "tiles.pack").writeBytes(tilesBytes)
        File(sheet.dir, "journal.bin").writeBytes(journalBytes)
        File(sheet.dir, "undo.pack").writeBytes(undoBytes)
        File(sheet.dir, "thumb.png").writeBytes(thumbBytes)
        File(sheet.dir, "assets/photo.png").apply {
            parentFile?.mkdirs()
            writeBytes(assetBytes)
        }
        val tsrBytes = byteArrayOf(0x30, 0x05, 0x02, 0x01, 0x00)
        val otsBytes = byteArrayOf(0x00, 0x4f, 0x70, 0x65, 0x6e)
        File(sheet.dir, "proof_receipts/sample.tsr").apply {
            parentFile?.mkdirs()
            writeBytes(tsrBytes)
        }
        File(sheet.dir, "proof_receipts/sample.ots").writeBytes(otsBytes)
        // Fichier temporaire et clé privée interdite qui ne doivent pas être inclus
        File(sheet.dir, "state.tmp").writeBytes(byteArrayOf(99))
        File(sheet.dir, "proof_receipts/leak.key").writeBytes(byteArrayOf(77))

        val exportPass = "phrase-secrete-esquisse".toCharArray()
        val container = backupVault.exportCarnetToBytes(carnet.dir, exportPass)
        assertTrue(exportPass.all { it == '\u0000' })

        // Vérification de la structure JSON interne via déchiffrement direct
        val rawJson = AndroidBackupVault(iterations = 1_000).decrypt(
            container,
            "phrase-secrete-esquisse".toCharArray(),
        )
        val jsonObj = SimpleJson.parseObjectOrNull(rawJson)!!
        assertEquals("esquisse-carnet", jsonObj["format"])
        assertEquals(1L, jsonObj["version"])
        assertTrue(jsonObj["carnet"] is Map<*, *>)

        val restorePass = "phrase-secrete-esquisse".toCharArray()
        val restored = backupVault.restoreCarnetFromBytes(
            container = container,
            passphrase = restorePass,
            restoredSuffix = "restauré",
        )
        assertTrue(restorePass.all { it == '\u0000' })

        // Nouveau carnet créé sans écraser l'original
        assertNotEquals(carnet.meta.id, restored.meta.id)
        assertEquals("Croquis Bretagne (restauré)", restored.meta.title)
        assertEquals(0xFFBAC6CF.toInt(), restored.meta.coverColorArgb)
        assertEquals(2, repo.listCarnets().size)

        val restoredSheet = restored.feuillets.single()
        assertEquals("Phare", restoredSheet.meta.title)
        assertEquals(PaperTint.MIST_BLUE.argb, restoredSheet.meta.paperColorArgb)
        assertEquals(GridType.DOTS, restoredSheet.meta.gridType)
        assertEquals(1200, restoredSheet.meta.widthPx)
        assertEquals(1920, restoredSheet.meta.heightPx)

        assertArrayEquals(stateBytes, File(restoredSheet.dir, "state.bin").readBytes())
        assertArrayEquals(tilesBytes, File(restoredSheet.dir, "tiles.pack").readBytes())
        assertArrayEquals(journalBytes, File(restoredSheet.dir, "journal.bin").readBytes())
        assertArrayEquals(undoBytes, File(restoredSheet.dir, "undo.pack").readBytes())
        assertArrayEquals(thumbBytes, File(restoredSheet.dir, "thumb.png").readBytes())
        assertArrayEquals(assetBytes, File(restoredSheet.dir, "assets/photo.png").readBytes())
        assertArrayEquals(tsrBytes, File(restoredSheet.dir, "proof_receipts/sample.tsr").readBytes())
        assertArrayEquals(otsBytes, File(restoredSheet.dir, "proof_receipts/sample.ots").readBytes())
        assertTrue(!File(restoredSheet.dir, "proof_receipts/leak.key").exists())
        assertTrue(!CarnetArchivePaths.isValidRelativePath("feuillet-1/proof_receipts/private.pem"))
        assertTrue(!CarnetArchivePaths.isValidRelativePath("feuillet-1/proof_receipts/../state.bin"))
    }

    @Test
    fun wrongPassphraseAndCorruptedContainerThrowTypedExceptions() {
        val repo = LibraryRepository(tempFolder.root) { 1000L }
        val backupVault = CarnetBackupVault(repo, AndroidBackupVault(iterations = 1_000))
        val carnet = repo.createCarnet("Test")
        repo.createFeuillet(carnet.meta.id, "Feuille 1")

        val container = backupVault.exportCarnetToBytes(carnet.dir, "bon-mot-de-passe".toCharArray())

        val badPass = "mauvais-mot-de-passe".toCharArray()
        try {
            backupVault.restoreCarnetFromBytes(container, badPass)
            fail("Une exception WrongPassphraseException était attendue")
        } catch (_: CarnetBackupException.WrongPassphraseException) {
            // Attendu
        }
        assertTrue(badPass.all { it == '\u0000' })

        try {
            backupVault.restoreCarnetFromBytes(byteArrayOf(1, 2, 3, 4), "bon-mot-de-passe".toCharArray())
            fail("Une exception CorruptedArchiveException était attendue")
        } catch (_: CarnetBackupException.CorruptedArchiveException) {
            // Attendu
        }
    }

    @Test
    fun rejectsTrappedAndUnknownPathsOnRestore() {
        val repo = LibraryRepository(tempFolder.root) { 1000L }
        val fakeVault = object : BackupVault {
            override fun encrypt(payloadUtf8: String, passphrase: CharArray): ByteArray =
                payloadUtf8.toByteArray(Charsets.UTF_8)

            override fun decrypt(container: ByteArray, passphrase: CharArray): String =
                String(container, Charsets.UTF_8)
        }
        val backupVault = CarnetBackupVault(repo, fakeVault)

        val trappedPaths = listOf(
            "../evil/state.bin",
            "feuillet1/../../etc/passwd",
            "/abs/feuillet1/state.bin",
            "feuillet1\\state.bin",
            "feuillet1/secret.txt",
            "feuillet1/.hidden",
            "feuillet1/state.bin.tmp",
            "feuillet1/assets/../state.bin",
            "feuillet1/assets",
            "seul",
        )

        val emptyB64 = Base64.getEncoder().encodeToString(byteArrayOf(1, 2))
        for (badPath in trappedPaths) {
            val payload = SimpleJson.formatCompactObject(
                linkedMapOf(
                    "format" to "esquisse-carnet",
                    "version" to 1,
                    "carnet" to linkedMapOf("title" to "Test"),
                    "files" to listOf(
                        linkedMapOf("path" to badPath, "data" to emptyB64),
                    ),
                ),
            )
            try {
                backupVault.restoreCarnetFromBytes(
                    payload.toByteArray(Charsets.UTF_8),
                    "passphrase123".toCharArray(),
                )
                fail("Chemin piégé accepté : $badPath")
            } catch (_: CarnetBackupException.CorruptedArchiveException) {
                // Attendu
            }
        }
    }

    @Test
    fun refusesCarnetAbove35MiBWithoutWritingPartialOutput() {
        val repo = LibraryRepository(tempFolder.root) { 1000L }
        val backupVault = CarnetBackupVault(repo, AndroidBackupVault(iterations = 1_000))
        val carnet = repo.createCarnet("Gros carnet")
        val sheet = repo.createFeuillet(carnet.meta.id, "Lourd")!!

        // Fichier creux de 35 Mo + 1024 octets
        val oversizeFile = File(sheet.dir, "tiles.pack")
        RandomAccessFile(oversizeFile, "rw").use { raf ->
            raf.setLength(CarnetBackupVault.MAX_RAW_CARNET_BYTES + 1024L)
        }

        val baos = ByteArrayOutputStream()
        val pass = "mot-de-passe-valide".toCharArray()
        try {
            backupVault.exportCarnetToStream(carnet.dir, pass, baos)
            fail("Une exception TooLargeException était attendue")
        } catch (e: CarnetBackupException.TooLargeException) {
            assertTrue(e.actualBytes > CarnetBackupVault.MAX_RAW_CARNET_BYTES)
        }
        assertEquals(0, baos.size())
        assertTrue(pass.all { it == '\u0000' })
    }

    @Test
    fun refusesShortPassphraseAndOpenCanvasCarnet() {
        val repo = LibraryRepository(tempFolder.root) { 1000L }
        val backupVault = CarnetBackupVault(repo, AndroidBackupVault(iterations = 1_000))
        val carnet = repo.createCarnet("Carnet")

        val shortPass = "1234567".toCharArray()
        try {
            backupVault.exportCarnetToBytes(carnet.dir, shortPass)
            fail("Mot de passe trop court accepté")
        } catch (_: CarnetBackupException.InvalidPassphraseFormatException) {
            // Attendu
        }
        assertTrue(shortPass.all { it == '\u0000' })

        val okPass = "12345678".toCharArray()
        try {
            backupVault.exportCarnetToBytes(carnet.dir, okPass, isCarnetOpenOnCanvas = true)
            fail("Carnet ouvert sur toile accepté")
        } catch (_: CarnetBackupException.CarnetOpenOnCanvasException) {
            // Attendu
        }
        assertTrue(okPass.all { it == '\u0000' })
    }

    @Test
    fun roundTripKeepsEveryStudioFile() {
        val repo = LibraryRepository(tempFolder.root) { 1000L }
        val backupVault = CarnetBackupVault(repo, AndroidBackupVault(iterations = 1_000))
        val carnet = repo.createCarnet("Atelier")
        val sheet = repo.createFeuillet(carnet.meta.id, "Feuille")!!
        val sheetFiles = listOf(
            "export-regions.json",
            "visibility-compositions.json",
            "variant-board.json",
            "flat-swatches.json",
            "reference.jpg",
            "reference-2.jpg",
            "reference-6.jpg",
            "named-selections/Ciel%20haut.sel",
            "named-selections/.brouillon.sel",
            "assets/import_3.png.indices",
            "assets/detach_12.tiles",
        )
        for (path in sheetFiles) {
            File(sheet.dir, path).apply { parentFile?.mkdirs() }.writeText(path)
        }
        repo.saveFeuilletReference(
            sheet.dir,
            ReferenceState(0f, 0f, 0.3f, images = listOf("reference.jpg", "reference-2.jpg", "reference-6.jpg")),
        )
        File(carnet.dir, "export-recipes.json").writeText("recettes")

        val container = backupVault.exportCarnetToBytes(carnet.dir, "phrase-secrete".toCharArray())
        val restored = backupVault.restoreCarnetFromBytes(container, "phrase-secrete".toCharArray(), "restauré")

        val dir = restored.feuillets.single().dir
        for (path in sheetFiles) assertEquals(path, File(dir, path).readText())
        assertEquals("recettes", File(restored.dir, "export-recipes.json").readText())
    }

    @Test
    fun removedReferenceImagesStayOutOfTheBackup() {
        val repo = LibraryRepository(tempFolder.root) { 1000L }
        val backupVault = CarnetBackupVault(repo, AndroidBackupVault(iterations = 1_000))
        val carnet = repo.createCarnet("Atelier")
        val kept = repo.createFeuillet(carnet.meta.id, "Gardée")!!
        val closed = repo.createFeuillet(carnet.meta.id, "Fermée")!!
        for (sheet in listOf(kept, closed)) {
            File(sheet.dir, "reference.jpg").writeText("a")
            File(sheet.dir, "reference-2.jpg").writeText("b")
        }
        // Métadonnées d'avant la planche : une image, sans liste. L'autre feuille n'a plus de référence du tout.
        repo.saveFeuilletReference(kept.dir, ReferenceState(0f, 0f, 0.3f))

        val container = backupVault.exportCarnetToBytes(carnet.dir, "phrase-secrete".toCharArray())
        val restored = backupVault.restoreCarnetFromBytes(container, "phrase-secrete".toCharArray(), "restauré")

        val names = restored.feuillets.flatMap { sheet ->
            sheet.dir.list().orEmpty().filter { it.startsWith("reference") }
        }
        assertEquals(listOf("reference.jpg"), names)
    }

    @Test
    fun newBackupPathsStayStrict() {
        assertTrue(CarnetArchivePaths.isValidRelativePath("export-recipes.json"))
        listOf(
            "state.bin",
            "../export-recipes.json",
            "f/named-selections/../meta.json",
            "f/named-selections/a/b.sel",
            "f/named-selections/a.json",
            "f/named-selections/a b.sel",
            "f/export-recipes.json",
            "f/autre/a.sel",
        ).forEach { assertFalse(it, CarnetArchivePaths.isValidRelativePath(it)) }
    }
}
