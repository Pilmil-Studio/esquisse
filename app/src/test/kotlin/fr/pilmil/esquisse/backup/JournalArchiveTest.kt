package fr.pilmil.esquisse.backup

import fr.pilmil.esquisse.library.GridType
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.PaperTint
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.CRC32
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream
import java.util.zip.ZipOutputStream

class JournalArchiveTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    // ---- Chemins ----

    @Test
    fun entryNamesAreWhitelisted() {
        assertTrue(JournalArchiveFormat.isValidEntryName("manifest.json"))
        assertTrue(JournalArchiveFormat.isValidEntryName("meta.json"))
        assertTrue(JournalArchiveFormat.isValidEntryName("journal.bin"))
        assertTrue(JournalArchiveFormat.isValidEntryName("assets/import_12.png"))
    }

    @Test
    fun entryNamesRejectZipSlipAndUnknownFiles() {
        val bad = listOf(
            "../evil.bin",
            "assets/../journal.bin",
            "assets/../../evil.png",
            "/journal.bin",
            "\\journal.bin",
            "assets\\import_1.png",
            "assets/import_1.png/",
            "assets/sub/import_1.png",
            "assets/import_.png",
            "assets/import_1.PNG",
            "assets/import_1.png\u0000",
            "assets/import_1.png\n",
            "assets/import_1234567890123.png",
            "C:/journal.bin",
            "state.bin",
            "tiles.pack",
            "undo.pack",
            "thumb.png",
            "Journal.bin",
            "./journal.bin",
            ".hidden",
            "",
        )
        for (name in bad) {
            assertFalse("devrait être refusé : '$name'", JournalArchiveFormat.isValidEntryName(name))
        }
    }

    @Test
    fun assetPathsFromJournalFollowTheSameRule() {
        assertTrue(JournalArchiveFormat.isAssetPath("assets/import_7.png"))
        assertFalse(JournalArchiveFormat.isAssetPath("assets/../import_7.png"))
        assertFalse(JournalArchiveFormat.isAssetPath("/assets/import_7.png"))
    }

    @Test
    fun fileNameUsesTitleAndDate() {
        val name = JournalArchiveFormat.fileName("Phare / Bretagne : été", 1_700_000_000_000L)
        assertTrue(name, name.startsWith("Esquisse_Phare_Bretagne_été_2023"))
        assertTrue(name.endsWith(".esqj"))
        assertFalse(name.contains('/'))
        assertTrue(JournalArchiveFormat.fileName("  ", 0L).startsWith("Esquisse_feuillet_"))
    }

    // ---- Manifeste ----

    @Test
    fun manifestRoundTrips() {
        val manifest = JournalManifest(canvasWidth = 1200, canvasHeight = 1920, steps = 42, createdAtMs = 5L)
        assertEquals(manifest, JournalManifest.parse(manifest.toJson()))
    }

    @Test
    fun manifestRejectsWrongFormatVersionAndSizes() {
        fun reasonOf(json: String): JournalArchiveException.Reason {
            try {
                JournalManifest.parse(json)
            } catch (e: JournalArchiveException) {
                return e.reason
            }
            fail("le manifeste aurait dû être refusé : $json")
            throw IllegalStateException()
        }

        val ok = JournalManifest(800, 600, 3).toJson()
        assertNotNull(JournalManifest.parse(ok))
        assertEquals(JournalArchiveException.Reason.CORRUPTED, reasonOf("pas du json"))
        assertEquals(JournalArchiveException.Reason.CORRUPTED, reasonOf(ok.replace("esquisse-journal", "autre")))
        assertEquals(
            JournalArchiveException.Reason.UNSUPPORTED_VERSION,
            reasonOf(JournalManifest(800, 600, 3, formatVersion = 2).toJson()),
        )
        assertEquals(
            JournalArchiveException.Reason.CORRUPTED,
            reasonOf(JournalManifest(800, 600, 3, formatVersion = 0).toJson()),
        )
        assertEquals(
            JournalArchiveException.Reason.CANVAS_UNSUPPORTED,
            reasonOf(JournalManifest(100_000, 600, 3).toJson()),
        )
        assertEquals(
            JournalArchiveException.Reason.CANVAS_UNSUPPORTED,
            reasonOf(JournalManifest(10, 600, 3).toJson()),
        )
        assertEquals(JournalArchiveException.Reason.EMPTY, reasonOf(JournalManifest(800, 600, 0).toJson()))
        assertEquals(JournalArchiveException.Reason.CORRUPTED, reasonOf(JournalManifest(800, 600, -1).toJson()))
    }

    // ---- Journal ----

    @Test
    fun scannerCountsStepsLikeTheEngineAndCollectsAssets() {
        val scan = JournalScanner.scan(ByteArrayInputStream(sampleJournal()), sampleJournal().size.toLong())
        // trait (1) + import (1) + annulation (1)
        assertEquals(3, scan.steps)
        assertEquals(5, scan.records)
        assertEquals(setOf("assets/import_4.png"), scan.assetPaths)
        assertEquals(sampleJournal().size.toLong(), scan.validEnd)
        assertEquals(scan.validEnd, scan.cleanEnd)
    }

    @Test
    fun scannerStopsOnTornTailAndExcludesOpenStroke() {
        val base = sampleJournal()
        val openStroke = record(1, 6) + record(2, 7)
        val torn = record(2, 8).copyOf(10)
        val bytes = base + openStroke + torn
        val scan = JournalScanner.scan(ByteArrayInputStream(bytes), bytes.size.toLong())
        assertEquals(base.size.toLong() + openStroke.size, scan.validEnd)
        assertEquals(base.size.toLong(), scan.cleanEnd)
        assertEquals(3, scan.steps)
    }

    @Test
    fun scannerSkipsProvenanceRecordsWithoutBreakingStepCount() {
        val bytes = record(28, 1, ByteArray(16)) +
            record(29, 2, ByteArray(8)) +
            record(1, 3) +
            record(2, 4, byteArrayOf(1, 2, 3)) +
            record(3, 5) +
            record(29, 6, ByteArray(8))
        val scan = JournalScanner.scan(ByteArrayInputStream(bytes), bytes.size.toLong())
        assertEquals(1, scan.steps)
        assertEquals(6, scan.records)
        assertEquals(bytes.size.toLong(), scan.validEnd)
        assertEquals(bytes.size.toLong(), scan.cleanEnd)
    }

    @Test
    fun scannerReadsEveryRecordTypeAndCountsStepsLikeTheEngine() {
        val types = (5..8) + (10..27)
        val bytes = types.mapIndexed { i, type -> record(type, i + 1L) }.reduce(ByteArray::plus)
        val scan = JournalScanner.scan(ByteArrayInputStream(bytes), bytes.size.toLong())
        assertEquals(types.size, scan.records)
        assertEquals(types.count { it !in 22..26 }, scan.steps)
        assertEquals(bytes.size.toLong(), scan.cleanEnd)
    }

    @Test
    fun scannerStopsOnBadCrcAndNonIncreasingSeq() {
        val first = record(1, 1) + record(3, 2)
        val corrupted = record(5, 3).also { it[it.size - 1] = (it[it.size - 1].toInt() xor 0x55).toByte() }
        var bytes = first + corrupted
        assertEquals(first.size.toLong(), JournalScanner.scan(ByteArrayInputStream(bytes), bytes.size.toLong()).validEnd)
        bytes = first + record(5, 2)
        assertEquals(first.size.toLong(), JournalScanner.scan(ByteArrayInputStream(bytes), bytes.size.toLong()).validEnd)
    }

    @Test
    fun scannerRejectsImportOutsideAssetsDirectory() {
        val bytes = record(9, 1, importPayload("assets/../../evil.png"))
        try {
            JournalScanner.scan(ByteArrayInputStream(bytes), bytes.size.toLong())
            fail("un chemin d'import hors assets doit être refusé")
        } catch (e: JournalArchiveException) {
            assertEquals(JournalArchiveException.Reason.CORRUPTED, e.reason)
        }
    }

    // ---- state.bin vierge ----

    @Test
    fun initialStateHasEngineV2Layout() {
        val bytes = InitialDocState.bytes(1200, 1920)
        val buf = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
        assertEquals(2, buf.get().toInt())
        assertEquals(1200, buf.getInt())
        assertEquals(1920, buf.getInt())
        assertEquals(0L, buf.getLong())
        val packLen = buf.getInt()
        val pack = ByteArray(packLen).also { buf.get(it) }
        assertEquals("tiles.pack", String(pack, Charsets.US_ASCII))
        assertEquals(1, buf.getInt()) // un calque
        assertEquals(1, buf.getInt()) // id
        assertEquals(0, buf.getInt()) // ordre
        assertEquals(1f, buf.getFloat(), 0f)
        assertEquals(0, buf.getInt()) // normal
        assertEquals(1, buf.get().toInt()) // visible
        assertEquals(0, buf.getInt()) // nom vide
        assertEquals(0, buf.getInt()) // tuiles
        assertEquals(0, buf.getInt()) // historique
        val payloadEnd = buf.position()
        val crc = CRC32().apply { update(bytes, 0, payloadEnd) }.value
        assertEquals(crc, buf.getInt().toLong() and 0xFFFFFFFFL)
        assertEquals(bytes.size, buf.position())
    }

    // ---- Export puis import ----

    @Test
    fun exportThenImportRebuildsAReplayableSheet() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Source")
        val sheet = repo.createFeuillet(
            carnetId = carnet.meta.id,
            title = "Phare",
            paperColorArgb = PaperTint.MIST_BLUE.argb,
            gridType = GridType.DOTS,
            physicalPaper = fr.pilmil.esquisse.engine.PaperFormat(120.0, 192.0, 254),
            widthPx = 1200,
            heightPx = 1920,
        )!!
        val positioned = importPayload("assets/import_4.png").apply { this[0] = 3 } + ByteArray(8)
        val detach = byteArrayOf(1, 25, 2, 0, 0, 0, 1, '5'.code.toByte())
        val journal = record(9, 4, positioned) + record(7, 5, detach)
        val torn = journal + record(1, 6) + record(2, 7) // trait en cours : exclu de l'archive
        File(sheet.dir, "journal.bin").writeBytes(torn)
        val png = byteArrayOf(0x89.toByte(), 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 1, 2, 3)
        File(sheet.dir, "assets").mkdirs()
        File(sheet.dir, "assets/import_4.png").writeBytes(png)
        val indices = ByteBuffer.allocate(1045).order(ByteOrder.LITTLE_ENDIAN).apply {
            put("EFI1".toByteArray())
            putInt(0)
            putInt(0)
            putInt(1)
            putInt(1)
            position(1044)
            put(1)
        }.array()
        File(sheet.dir, "assets/import_4.png.indices").writeBytes(indices)
        File(sheet.dir, "assets/detach_5.tiles").writeBytes(byteArrayOf())
        File(sheet.dir, "tiles.pack").writeBytes(byteArrayOf(9, 9, 9)) // ne doit pas être archivé
        File(sheet.dir, "state.bin").writeBytes(byteArrayOf(8, 8))

        val out = ByteArrayOutputStream()
        val manifest = JournalArchiveWriter.export(sheet.dir, repo.readFeuilletMeta(sheet.dir), 1200, 1920, out, nowMs = 77L)
        assertEquals(JournalManifest(1200, 1920, 2, 77L), manifest)

        val names = zipEntryNames(out.toByteArray())
        assertEquals(listOf(
            "manifest.json", "meta.json", "journal.bin", "assets/detach_5.tiles",
            "assets/import_4.png", "assets/import_4.png.indices",
        ), names)

        val target = repo.createCarnet("Cible")
        val imported = JournalArchiveReader(repo).importInto(
            carnetId = target.meta.id,
            input = ByteArrayInputStream(out.toByteArray()),
            titleSuffix = "archive",
            canvasAccepted = { w, h -> w == 1200 && h == 1920 },
        )

        assertEquals("Phare (archive)", imported.meta.title)
        assertEquals(PaperTint.MIST_BLUE.argb, imported.meta.paperColorArgb)
        assertEquals(GridType.DOTS, imported.meta.gridType)
        assertEquals(fr.pilmil.esquisse.engine.PaperFormat(120.0, 192.0, 254), imported.meta.physicalPaper)
        assertEquals(1200, imported.meta.widthPx)
        assertEquals(1920, imported.meta.heightPx)
        assertArrayEquals(journal, File(imported.dir, "journal.bin").readBytes())
        assertArrayEquals(png, File(imported.dir, "assets/import_4.png").readBytes())
        assertArrayEquals(indices, File(imported.dir, "assets/import_4.png.indices").readBytes())
        assertArrayEquals(InitialDocState.bytes(1200, 1920), File(imported.dir, "state.bin").readBytes())
        assertTrue(File(imported.dir, "assets/detach_5.tiles").isFile)
        assertFalse(File(imported.dir, "tiles.pack").exists())
        // Pas de dossier temporaire résiduel dans le carnet cible.
        assertEquals(listOf(imported.dir.name), target.dir.listFiles()!!.filter { it.isDirectory }.map { it.name })
    }

    @Test
    fun exportRefusesSheetsWhoseBaseIsNotInTheJournal() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Source")
        val sheet = repo.createFeuillet(carnet.meta.id, "Importé", widthPx = 800, heightPx = 600)!!
        File(sheet.dir, "journal.bin").writeBytes(sampleJournal())
        File(sheet.dir, "assets").mkdirs()
        File(sheet.dir, "assets/import_4.png").writeBytes(byteArrayOf(1))
        repo.markImportedBase(carnet.meta.id, sheet.meta.id)
        assertReason(JournalArchiveException.Reason.BASE_NOT_IN_JOURNAL) {
            JournalArchiveWriter.export(sheet.dir, repo.readFeuilletMeta(sheet.dir), 800, 600, ByteArrayOutputStream())
        }
    }

    @Test
    fun exportRefusesSheetsWithAnActiveLink() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Source")
        val sheet = repo.createFeuillet(carnet.meta.id, "Lié", widthPx = 800, heightPx = 600)!!
        File(sheet.dir, "journal.bin").writeBytes(sampleJournal())
        val output = ByteArrayOutputStream()
        assertReason(JournalArchiveException.Reason.LINKED_LAYERS) {
            JournalArchiveWriter.export(
                sheet.dir, repo.readFeuilletMeta(sheet.dir), 800, 600, output,
                sheetDependencies = { setOf("feuillet-source") },
            )
        }
        assertEquals(0, output.size())
    }

    @Test
    fun exportRefusesEmptyJournalAndMissingAsset() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Source")
        val sheet = repo.createFeuillet(carnet.meta.id, "Vide", widthPx = 800, heightPx = 600)!!
        assertReason(JournalArchiveException.Reason.EMPTY) {
            JournalArchiveWriter.export(sheet.dir, repo.readFeuilletMeta(sheet.dir), 800, 600, ByteArrayOutputStream())
        }
        File(sheet.dir, "journal.bin").writeBytes(sampleJournal()) // référence assets/import_4.png, absent
        assertReason(JournalArchiveException.Reason.CORRUPTED) {
            JournalArchiveWriter.export(sheet.dir, repo.readFeuilletMeta(sheet.dir), 800, 600, ByteArrayOutputStream())
        }
    }

    // ---- Import : validation stricte ----

    @Test
    fun importRejectsZipSlipEntriesWithoutCreatingAnything() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Cible")
        val zip = buildZip(
            "manifest.json" to JournalManifest(800, 600, 3).toJson().toByteArray(),
            "../evil.bin" to byteArrayOf(1, 2, 3),
        )
        assertReason(JournalArchiveException.Reason.CORRUPTED) {
            JournalArchiveReader(repo).importInto(carnet.meta.id, ByteArrayInputStream(zip), "archive") { _, _ -> true }
        }
        assertFalse(File(tempFolder.root, "carnets/evil.bin").exists())
        assertFalse(File(tempFolder.root, "evil.bin").exists())
        assertTrue(repo.listFeuillets(carnet.meta.id).isEmpty())
        assertTrue(carnet.dir.listFiles()!!.none { it.isDirectory })
    }

    @Test
    fun importRejectsUnknownFilesIncompleteArchivesAndNonZip() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Cible")
        fun importBytes(bytes: ByteArray) =
            JournalArchiveReader(repo).importInto(carnet.meta.id, ByteArrayInputStream(bytes), "archive") { _, _ -> true }

        assertReason(JournalArchiveException.Reason.CORRUPTED) {
            importBytes(buildZip("tiles.pack" to byteArrayOf(1)))
        }
        assertReason(JournalArchiveException.Reason.CORRUPTED) {
            importBytes(byteArrayOf(1, 2, 3, 4, 5))
        }
        assertReason(JournalArchiveException.Reason.CORRUPTED) {
            importBytes(buildZip("manifest.json" to JournalManifest(800, 600, 3).toJson().toByteArray()))
        }
        assertTrue(repo.listFeuillets(carnet.meta.id).isEmpty())
    }

    @Test
    fun importRejectsUnsupportedVersionAndUnusableCanvas() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Cible")
        val journal = record(1, 1) + record(3, 2)
        val meta = """{"title":"X"}""".toByteArray()

        val future = buildZip(
            "manifest.json" to JournalManifest(800, 600, 1, formatVersion = 2).toJson().toByteArray(),
            "meta.json" to meta,
            "journal.bin" to journal,
        )
        assertReason(JournalArchiveException.Reason.UNSUPPORTED_VERSION) {
            JournalArchiveReader(repo).importInto(carnet.meta.id, ByteArrayInputStream(future), "archive") { _, _ -> true }
        }

        val current = buildZip(
            "manifest.json" to JournalManifest(800, 600, 1).toJson().toByteArray(),
            "meta.json" to meta,
            "journal.bin" to journal,
        )
        assertReason(JournalArchiveException.Reason.CANVAS_UNSUPPORTED) {
            JournalArchiveReader(repo).importInto(carnet.meta.id, ByteArrayInputStream(current), "archive") { _, _ -> false }
        }
        // Le même contenu passe quand la toile est acceptée.
        val ok = JournalArchiveReader(repo).importInto(carnet.meta.id, ByteArrayInputStream(current), "archive") { _, _ -> true }
        assertEquals("X (archive)", ok.meta.title)
        assertEquals(1, repo.listFeuillets(carnet.meta.id).size)
    }

    @Test
    fun importRejectsInconsistentStepCountAndMissingAsset() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Cible")
        val meta = """{"title":"X"}""".toByteArray()
        val wrongSteps = buildZip(
            "manifest.json" to JournalManifest(800, 600, 5).toJson().toByteArray(),
            "meta.json" to meta,
            "journal.bin" to (record(1, 1) + record(3, 2)),
        )
        assertReason(JournalArchiveException.Reason.CORRUPTED) {
            JournalArchiveReader(repo).importInto(carnet.meta.id, ByteArrayInputStream(wrongSteps), "archive") { _, _ -> true }
        }
        val missingAsset = buildZip(
            "manifest.json" to JournalManifest(800, 600, 3).toJson().toByteArray(),
            "meta.json" to meta,
            "journal.bin" to sampleJournal(),
        )
        assertReason(JournalArchiveException.Reason.CORRUPTED) {
            JournalArchiveReader(repo).importInto(carnet.meta.id, ByteArrayInputStream(missingAsset), "archive") { _, _ -> true }
        }
        val tornJournal = buildZip(
            "manifest.json" to JournalManifest(800, 600, 1).toJson().toByteArray(),
            "meta.json" to meta,
            "journal.bin" to (record(1, 1) + record(3, 2) + byteArrayOf(1, 2, 3)),
        )
        assertReason(JournalArchiveException.Reason.CORRUPTED) {
            JournalArchiveReader(repo).importInto(carnet.meta.id, ByteArrayInputStream(tornJournal), "archive") { _, _ -> true }
        }
        assertTrue(repo.listFeuillets(carnet.meta.id).isEmpty())
    }

    @Test
    fun importEnforcesSizeLimits() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Cible")
        val journal = record(1, 1) + record(3, 2)
        val zip = buildZip(
            "manifest.json" to JournalManifest(800, 600, 1).toJson().toByteArray(),
            "meta.json" to """{"title":"X"}""".toByteArray(),
            "journal.bin" to journal,
        )
        // Journal plus gros que le plafond décompressé.
        assertReason(JournalArchiveException.Reason.TOO_LARGE) {
            JournalArchiveReader(repo, maxJournalBytes = journal.size - 1L)
                .importInto(carnet.meta.id, ByteArrayInputStream(zip), "archive") { _, _ -> true }
        }
        // Archive plus grosse que le plafond compressé.
        assertReason(JournalArchiveException.Reason.TOO_LARGE) {
            JournalArchiveReader(repo, maxArchiveBytes = zip.size - 1L)
                .importInto(carnet.meta.id, ByteArrayInputStream(zip), "archive") { _, _ -> true }
        }
        // Total décompressé.
        assertReason(JournalArchiveException.Reason.TOO_LARGE) {
            JournalArchiveReader(repo, maxTotalBytes = 10L)
                .importInto(carnet.meta.id, ByteArrayInputStream(zip), "archive") { _, _ -> true }
        }
        // Bombe de décompression : 1 Mo de zéros pour un plafond de 1 Ko.
        val bomb = buildZip("journal.bin" to ByteArray(1024 * 1024))
        assertReason(JournalArchiveException.Reason.TOO_LARGE) {
            JournalArchiveReader(repo, maxJournalBytes = 1024L)
                .importInto(carnet.meta.id, ByteArrayInputStream(bomb), "archive") { _, _ -> true }
        }
        assertTrue(repo.listFeuillets(carnet.meta.id).isEmpty())
    }

    // ---- Utilitaires ----

    // ---- Polices des calques texte ----

    @Test
    fun fontsOfTextLayersTravelWithTheArchive() {
        val font = File("src/main/assets/fonts/mono.ttf").readBytes()
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Source")
        val sheet = repo.createFeuillet(carnet.meta.id, "Titre", widthPx = 1200, heightPx = 1920)!!
        // Du texte seul : le moteur ne compte aucune étape pour TEXT_LAYER.
        File(sheet.dir, "journal.bin").writeBytes(record(23, 1, textLayerPayload("user-a-0123456789abcdef.ttf")))
        File(sheet.dir, "fonts").mkdirs()
        File(sheet.dir, "fonts/user-a-0123456789abcdef.ttf").writeBytes(font)
        File(sheet.dir, "fonts/unused.ttf").writeBytes(font)

        val out = ByteArrayOutputStream()
        JournalArchiveWriter.export(sheet.dir, repo.readFeuilletMeta(sheet.dir), 1200, 1920, out)
        assertTrue("fonts/user-a-0123456789abcdef.ttf" in zipEntryNames(out.toByteArray()))
        assertFalse("fonts/unused.ttf" in zipEntryNames(out.toByteArray()))

        val imported = JournalArchiveReader(repo).importInto(
            repo.createCarnet("Cible").meta.id, ByteArrayInputStream(out.toByteArray()), "archive",
        ) { _, _ -> true }
        assertArrayEquals(font, File(imported.dir, "fonts/user-a-0123456789abcdef.ttf").readBytes())
    }

    @Test
    fun everyShippedFontPassesTheImportCheck() {
        for (name in listOf("sans", "serif", "mono", "display")) {
            val check = fr.pilmil.esquisse.prefs.SfntValidator.check(File("src/main/assets/fonts/$name.ttf"))
            assertTrue(name, check is fr.pilmil.esquisse.prefs.SfntCheck.Valid)
        }
    }

    @Test
    fun fontEntryNamesAreStrict() {
        assertTrue(JournalArchiveFormat.isValidEntryName("fonts/sans.ttf"))
        assertTrue(JournalArchiveFormat.isValidEntryName("fonts/user-a-0123.otf"))
        for (name in listOf("fonts/../a.ttf", "fonts/a..ttf", "fonts/sub/a.ttf", "fonts/a.exe", "fonts/.ttf", "fonts/a.ttf/",
            "fonts/" + "a".repeat(64) + ".ttf")) {
            assertFalse(name, JournalArchiveFormat.isValidEntryName(name))
        }
    }

    @Test
    fun importRejectsDamagedAndOversizedFonts() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Cible")
        val journal = record(23, 1, textLayerPayload("a.ttf")) + record(5, 2)
        fun archive(font: ByteArray) = buildZip(
            "manifest.json" to JournalManifest(1200, 1920, 1).toJson().toByteArray(),
            "meta.json" to "{}".toByteArray(),
            "journal.bin" to journal,
            "fonts/a.ttf" to font,
        )
        assertReason(JournalArchiveException.Reason.CORRUPTED) {
            JournalArchiveReader(repo).importInto(carnet.meta.id, ByteArrayInputStream(archive(byteArrayOf(1, 2, 3))), "a") { _, _ -> true }
        }
        assertReason(JournalArchiveException.Reason.TOO_LARGE) {
            val big = ByteArray((JournalArchiveFormat.MAX_FONT_BYTES + 1L).toInt())
            JournalArchiveReader(repo).importInto(carnet.meta.id, ByteArrayInputStream(archive(big)), "a") { _, _ -> true }
        }
        assertEquals(emptyList<File>(), carnet.dir.listFiles()!!.filter { it.isDirectory })
    }

    @Test
    fun exportRefusesASheetWhoseTextFontIsMissing() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Source")
        val sheet = repo.createFeuillet(carnet.meta.id, "Titre", widthPx = 1200, heightPx = 1920)!!
        File(sheet.dir, "journal.bin").writeBytes(record(23, 1, textLayerPayload("a.ttf")) + record(5, 2))
        assertReason(JournalArchiveException.Reason.MISSING_FONT) {
            JournalArchiveWriter.export(sheet.dir, repo.readFeuilletMeta(sheet.dir), 1200, 1920, ByteArrayOutputStream())
        }
    }

    @Test
    fun importRefusesAnArchiveThatLostAnExpectedFontButAcceptsOlderOnes() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Cible")
        fun archive(manifest: String) = buildZip(
            "manifest.json" to manifest.toByteArray(),
            "meta.json" to "{}".toByteArray(),
            "journal.bin" to record(23, 1, textLayerPayload("a.ttf")) + record(5, 2),
        )
        val expecting = JournalManifest(1200, 1920, 1, fonts = listOf("fonts/a.ttf")).toJson()
        assertReason(JournalArchiveException.Reason.CORRUPTED) {
            JournalArchiveReader(repo).importInto(carnet.meta.id, ByteArrayInputStream(archive(expecting)), "a") { _, _ -> true }
        }
        // Une archive écrite avant que les polices voyagent ne les annonce pas : elle reste lisible.
        val older = JournalManifest(1200, 1920, 1).toJson()
        JournalArchiveReader(repo).importInto(carnet.meta.id, ByteArrayInputStream(archive(older)), "a") { _, _ -> true }
    }

    @Test
    fun importRejectsDataHiddenInADirectoryEntry() {
        val repo = LibraryRepository(tempFolder.root)
        val carnet = repo.createCarnet("Cible")
        for (directory in listOf("fonts/", "assets/")) {
            val zip = buildZip(
                directory to ByteArray(1024 * 1024),
                "manifest.json" to JournalManifest(1200, 1920, 1).toJson().toByteArray(),
                "meta.json" to "{}".toByteArray(),
                "journal.bin" to record(5, 1),
            )
            assertReason(JournalArchiveException.Reason.CORRUPTED) {
                JournalArchiveReader(repo).importInto(carnet.meta.id, ByteArrayInputStream(zip), "a") { _, _ -> true }
            }
        }
    }

    private fun textLayerPayload(fontId: String): ByteArray {
        val f = fontId.toByteArray(Charsets.UTF_8)
        val buf = ByteBuffer.allocate(48 + f.size).order(ByteOrder.LITTLE_ENDIAN)
        buf.put(1.toByte()).put(1.toByte()).putInt(2).putInt(0).putInt(-1)
        buf.putFloat(0f).putFloat(0f).putFloat(72f).putFloat(0f).putInt(-1).putInt(0)
        buf.putInt(f.size).put(f).putInt(2).put("ab".toByteArray())
        return buf.array()
    }

    private fun assertReason(expected: JournalArchiveException.Reason, block: () -> Unit) {
        try {
            block()
        } catch (e: JournalArchiveException) {
            assertEquals(e.message, expected, e.reason)
            return
        }
        fail("JournalArchiveException($expected) attendue")
    }

    private fun zipEntryNames(zip: ByteArray): List<String> {
        val names = ArrayList<String>()
        ZipInputStream(ByteArrayInputStream(zip)).use { input ->
            while (true) {
                val entry = input.nextEntry ?: break
                names.add(entry.name)
            }
        }
        return names
    }

    private fun buildZip(vararg entries: Pair<String, ByteArray>): ByteArray {
        val out = ByteArrayOutputStream()
        ZipOutputStream(out).use { zip ->
            for ((name, bytes) in entries) {
                zip.putNextEntry(ZipEntry(name))
                zip.write(bytes)
                zip.closeEntry()
            }
        }
        return out.toByteArray()
    }

    /** Trait (BEGIN, SAMPLES, END), import d'`assets/import_4.png`, annulation. */
    private fun sampleJournal(): ByteArray =
        record(1, 1) + record(2, 2, byteArrayOf(1, 2, 3)) + record(3, 3) +
            record(9, 4, importPayload("assets/import_4.png")) + record(5, 5)

    /** Enregistrement du journal : `[len][type][seq][charge utile][crc32]`, petit-boutiste. */
    private fun record(type: Int, seq: Long, payload: ByteArray = ByteArray(0)): ByteArray {
        val body = ByteBuffer.allocate(9 + payload.size).order(ByteOrder.LITTLE_ENDIAN)
        body.put(type.toByte())
        body.putLong(seq)
        body.put(payload)
        val bodyBytes = body.array()
        val crc = CRC32().apply { update(bodyBytes) }.value
        val frame = ByteBuffer.allocate(4 + bodyBytes.size + 4).order(ByteOrder.LITTLE_ENDIAN)
        frame.putInt(bodyBytes.size)
        frame.put(bodyBytes)
        frame.putInt(crc.toInt())
        return frame.array()
    }

    private fun importPayload(path: String): ByteArray {
        val p = path.toByteArray(Charsets.UTF_8)
        val buf = ByteBuffer.allocate(14 + p.size).order(ByteOrder.LITTLE_ENDIAN)
        buf.put(1.toByte()) // version de charge utile
        buf.putInt(1) // calque
        buf.putInt(0) // index d'insertion
        buf.put(0.toByte()) // mode
        buf.putInt(p.size)
        buf.put(p)
        return buf.array()
    }
}
