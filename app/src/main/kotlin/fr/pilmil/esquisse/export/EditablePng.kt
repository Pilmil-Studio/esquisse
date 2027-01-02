package fr.pilmil.esquisse.export

import fr.pilmil.esquisse.backup.CarnetArchivePaths
import fr.pilmil.esquisse.backup.JournalArchiveFormat
import fr.pilmil.esquisse.color.UserPalette
import fr.pilmil.esquisse.color.UserPalettesStore
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.EsquisseFiles
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.groupHiddenLayerIds
import java.io.DataInputStream
import java.io.DataOutputStream
import java.io.File
import java.io.InputStream
import java.io.OutputStream
import java.util.zip.CRC32
import java.util.zip.ZipEntry
import java.util.zip.ZipFile
import java.util.zip.ZipOutputStream

internal object EditablePng {
    private const val PROJECT = 0x65735155 // esQU, auxiliaire privé, à retirer si les pixels changent.
    private const val END = 0x49454e44
    private const val SIGNATURE = -8552249625308161526L
    private const val LIMIT = 256L * 1024 * 1024
    private const val JSON_LIMIT = 1024L * 1024
    private const val PALETTES = "palettes.json"

    fun export(sheet: FeuilletEntry, paletteFile: File, cache: File, output: OutputStream) {
        val raster = File.createTempFile("esquisse-preview", ".png", cache)
        try {
            val archive = File.createTempFile("esquisse-project", ".zip", cache)
            try {
                require(EsquisseFiles.sheetDependencies(sheet.dir.absolutePath).isEmpty())
                pack(sheet, paletteFile, archive)
                val snapshot = java.nio.file.Files.createTempDirectory(cache.toPath(), "esquisse-render").toFile()
                try {
                    unpack(archive, snapshot)
                    render(sheet.copy(dir = snapshot), raster)
                } finally {
                    snapshot.deleteRecursively()
                }
                raster.inputStream().buffered().use { png ->
                    attachProject(png, output, archive)
                }
            } finally {
                archive.delete()
            }
        } finally {
            raster.delete()
        }
    }

    private fun render(sheet: FeuilletEntry, raster: File) {
        val size = requireNotNull(EsquisseFiles.readDocSize(sheet.dir.absolutePath))
        val engine = EsquisseEngine(HeadlessSheetBands.HEADLESS_BUDGET, size.first, size.second, 1f, headless = true)
        try {
            check(engine.isCreated && engine.docOpen(sheet.dir.absolutePath) == EsquisseConstants.ES_OK)
            check(engine.layers().none { engine.sheetLink(it.id) != null })
            engine.layerSetGroupHidden(sheet.meta.layerFolders.groupHiddenLayerIds())
            val paper = ExportPaper.forPng(sheet.meta, withPaper = true)
            engine.setPresentOptions(paper.paperArgb, paper.grain, false, 0, 0f, 0)
            check(engine.exportPng(raster.absolutePath, paper.withPaper) == EsquisseConstants.ES_OK)
        } finally {
            engine.destroy()
        }
    }

    private fun pack(sheet: FeuilletEntry, palettes: File, archive: File) {
        val root = sheet.dir.canonicalFile
        val files = sheet.dir.walkTopDown().filter { it.isFile && !java.nio.file.Files.isSymbolicLink(it.toPath()) }
            .map { it.relativeTo(sheet.dir).invariantSeparatorsPath to it }
            .filter { (path, file) -> allowed(path) && file.canonicalFile == File(root, path) }
            .take(JournalArchiveFormat.MAX_ENTRIES).toList().toMutableList()
        if (palettes.isFile) {
            require(palettes.length() <= JSON_LIMIT)
            UserPalettesStore.decodeBackup(palettes.readText())
            files.add(PALETTES to palettes)
        }
        require(files.size < JournalArchiveFormat.MAX_ENTRIES && files.sumOf { it.second.length() } <= LIMIT)
        require(files.any { it.first == "state.bin" } && files.any { it.first == "meta.json" })
        ZipOutputStream(archive.outputStream().buffered()).use { zip ->
            for ((path, file) in files) {
                zip.putNextEntry(ZipEntry("v1/$path"))
                file.inputStream().use { it.copyTo(zip) }
                zip.closeEntry()
            }
        }
        require(archive.length() in 1..LIMIT)
    }

    fun restore(input: InputStream, repository: LibraryRepository, carnetId: String, cache: File): FeuilletEntry {
        val archive = File.createTempFile("esquisse-project", ".zip", cache)
        try {
            archive.outputStream().buffered().use { extractProject(input, it) }
            val draft = checkNotNull(repository.prepareImportedPage(carnetId, "", 0, 0))
            try {
                return restoreDraft(archive, draft, repository)
            } finally {
                repository.discardImportedPage(draft)
            }
        } finally {
            archive.delete()
        }
    }

    private fun restoreDraft(archive: File, draft: FeuilletEntry, repository: LibraryRepository): FeuilletEntry {
        val palettes = unpack(archive, draft.dir)
        val archivedMeta = repository.readFeuilletMeta(draft.dir, requireValidJson = true)
        val size = requireNotNull(EsquisseFiles.readDocSize(draft.dir.absolutePath))
        require(JournalArchiveFormat.isValidCanvas(size.first, size.second))
        require(EsquisseFiles.sheetDependencies(draft.dir.absolutePath).isEmpty())
        val meta = archivedMeta.copy(
            id = draft.meta.id,
            parentId = null,
            widthPx = size.first,
            heightPx = size.second,
        )
        val store = UserPalettesStore(File(repository.carnetsRoot.parentFile, PALETTES))
        if (palettes.isNotEmpty()) store.readForBackup()
        val published = checkNotNull(repository.publishImportedPage(draft.copy(meta = meta)))
        try {
            store.mergeBackup(palettes)
        } catch (e: Exception) {
            published.dir.deleteRecursively()
            throw e
        }
        return published
    }

    private fun unpack(archive: File, directory: File): List<UserPalette> {
        val seen = mutableSetOf<String>()
        val buffer = ByteArray(DEFAULT_BUFFER_SIZE)
        var total = 0L
        var palettes = emptyList<UserPalette>()
        ZipFile(archive).use { zip ->
            for (entry in zip.entries()) {
                val path = entry.name.removePrefix("v1/")
                require(!entry.isDirectory && path != entry.name && (path == PALETTES || allowed(path)))
                require(seen.add(path) && seen.size < JournalArchiveFormat.MAX_ENTRIES)
                val file = File(directory, path)
                file.parentFile?.mkdirs()
                var size = 0L
                val crc = CRC32()
                zip.getInputStream(entry).buffered().use { input ->
                    file.outputStream().use { output ->
                        while (true) {
                            val count = input.read(buffer)
                            if (count < 0) break
                            size += count
                            total += count
                            require(total <= LIMIT && (path !in setOf(PALETTES, "meta.json") || size <= JSON_LIMIT))
                            crc.update(buffer, 0, count)
                            output.write(buffer, 0, count)
                        }
                    }
                }
                require(size == entry.size && crc.value == entry.crc)
                if (path == PALETTES) {
                    palettes = UserPalettesStore.decodeBackup(file.readText())
                    check(file.delete())
                }
            }
        }
        return palettes
    }

    private fun allowed(path: String): Boolean =
        JournalArchiveFormat.isFontPath(path) ||
            CarnetArchivePaths.isValidRelativePath("sheet/$path") && path.substringAfterLast('.').lowercase() !in setOf("p12", "pfx", "jks", "keystore", "pem", "key")

    internal fun attachProject(input: InputStream, output: OutputStream, project: File) =
        transfer(input, output, null, project)

    internal fun extractProject(input: InputStream, output: OutputStream) =
        transfer(input, null, output, null)

    private fun transfer(input: InputStream, png: OutputStream?, project: OutputStream?, insert: File?) {
        val source = DataInputStream(input)
        val target = png?.let(::DataOutputStream)
        require(source.readLong() == SIGNATURE)
        target?.writeLong(SIGNATURE)
        var found = false
        var total = 0L
        val buffer = ByteArray(DEFAULT_BUFFER_SIZE)
        while (true) {
            val length = source.readInt()
            val typeBytes = ByteArray(4).also(source::readFully)
            val type = java.nio.ByteBuffer.wrap(typeBytes).int
            total += length.toLong() + 12
            require(length >= 0 && total <= LIMIT * 2)
            if (type == PROJECT) {
                require(!found && project != null && length.toLong() in 1..LIMIT)
                found = true
            }
            if (type == END) {
                require(length == 0 && (project == null || found))
                if (insert != null && target != null) writeProject(insert, target, buffer)
            }
            target?.writeInt(length)
            target?.write(typeBytes)
            val crc = CRC32().apply { update(typeBytes) }
            var left = length
            while (left > 0) {
                val count = minOf(left, buffer.size)
                source.readFully(buffer, 0, count)
                crc.update(buffer, 0, count)
                target?.write(buffer, 0, count)
                if (type == PROJECT) project?.write(buffer, 0, count)
                left -= count
            }
            val expected = source.readInt()
            require(crc.value.toInt() == expected)
            target?.writeInt(expected)
            if (type == END) break
        }
    }

    private fun writeProject(file: File, output: DataOutputStream, buffer: ByteArray) {
        val type = java.nio.ByteBuffer.allocate(4).putInt(PROJECT).array()
        val crc = CRC32().apply { update(type) }
        output.writeInt(file.length().toInt())
        output.write(type)
        file.inputStream().use { input ->
            while (true) {
                val count = input.read(buffer)
                if (count < 0) break
                crc.update(buffer, 0, count)
                output.write(buffer, 0, count)
            }
        }
        output.writeInt(crc.value.toInt())
    }
}
