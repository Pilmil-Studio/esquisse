package fr.pilmil.esquisse.provenance

import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream
import java.util.zip.ZipOutputStream

data class ProofBundleContents(
    val envelopeJson: String,
    val manifestBytes: ByteArray?,
    val journalBytes: ByteArray?,
    val assets: Map<String, ByteArray>,
    val timestamps: Map<String, ByteArray>,
)

/**
 * Lecture et écriture bornées des paquets de preuve `.esqproof` (archive ZIP locale).
 * Rejette toute traversée de chemin (`..`), les chemins absolus, les doublons et les bombes ZIP.
 */
object ProofArchiveBuilder {

    const val ENTRY_ENVELOPE = "proof_envelope.json"
    const val ENTRY_MANIFEST = "manifest.json"
    const val ENTRY_JOURNAL = "journal.bin"
    const val DIR_ASSETS = "assets/"
    const val DIR_TIMESTAMPS = "timestamps/"

    private const val MAX_ENTRY_BYTES: Long = 64L * 1024L * 1024L
    private const val MAX_TOTAL_BYTES: Long = 128L * 1024L * 1024L
    private const val MAX_ENTRIES: Int = 4096

    fun writeBundle(
        outFile: File,
        envelope: ProvenanceEnvelope,
        manifestBytes: ByteArray? = null,
        journalFile: File? = null,
        assetFiles: Map<String, File> = emptyMap(),
        receiptFiles: Map<String, ByteArray> = emptyMap(),
    ) {
        outFile.parentFile?.mkdirs()
        ZipOutputStream(outFile.outputStream().buffered()).use { zip ->
            writeEntry(zip, ENTRY_ENVELOPE, envelope.toJson(pretty = false).toByteArray(Charsets.UTF_8))
            if (manifestBytes != null) {
                writeEntry(zip, ENTRY_MANIFEST, manifestBytes)
            }
            if (journalFile != null && journalFile.isFile) {
                writeEntryFromFile(zip, ENTRY_JOURNAL, journalFile)
            }
            for ((name, file) in assetFiles.toSortedMap()) {
                if (!file.isFile) continue
                val entryName = if (REPLAY_SUBDIRS.any { name.startsWith(it) }) {
                    require(isSafeZipPath(name)) { "Chemin d'actif ZIP interdit : $name" }
                    name
                } else {
                    "$DIR_ASSETS${sanitizeLeafName(name)}"
                }
                writeEntryFromFile(zip, entryName, file)
            }
            for ((name, bytes) in receiptFiles.toSortedMap()) {
                val cleanName = sanitizeLeafName(name)
                writeEntry(zip, "$DIR_TIMESTAMPS$cleanName", bytes)
            }
        }
    }

    fun readBundle(zipBytes: ByteArray): Result<ProofBundleContents> = runCatching {
        var envelopeJson: String? = null
        var manifestBytes: ByteArray? = null
        var journalBytes: ByteArray? = null
        val assets = LinkedHashMap<String, ByteArray>()
        val timestamps = LinkedHashMap<String, ByteArray>()
        val seen = HashSet<String>()
        var totalBytes = 0L
        var entryCount = 0

        ZipInputStream(ByteArrayInputStream(zipBytes)).use { zis ->
            while (true) {
                val entry = zis.nextEntry ?: break
                entryCount++
                require(entryCount <= MAX_ENTRIES) { "Trop d'entrées dans le paquet .esqproof" }
                val name = entry.name
                if (entry.isDirectory) {
                    val trimmed = name.removeSuffix("/")
                    require(trimmed.isEmpty() || isSafeZipPath(trimmed)) { "Chemin ZIP interdit : $name" }
                    continue
                }
                require(isSafeZipPath(name)) { "Chemin ZIP interdit : $name" }
                require(seen.add(name)) { "Entrée ZIP en double : $name" }

                val data = readBounded(zis, MAX_ENTRY_BYTES)
                totalBytes += data.size.toLong()
                require(totalBytes <= MAX_TOTAL_BYTES) { "Paquet .esqproof trop volumineux" }

                when {
                    name == ENTRY_ENVELOPE -> envelopeJson = data.toString(Charsets.UTF_8)
                    name == ENTRY_MANIFEST -> manifestBytes = data
                    name == ENTRY_JOURNAL -> journalBytes = data
                    name.startsWith(DIR_ASSETS) -> assets[name.removePrefix(DIR_ASSETS)] = data
                    REPLAY_SUBDIRS.any { name.startsWith(it) } -> assets[name] = data
                    name.startsWith(DIR_TIMESTAMPS) -> timestamps[name.removePrefix(DIR_TIMESTAMPS)] = data
                }
                zis.closeEntry()
            }
        }

        val finalEnvelope = envelopeJson ?: error("Entrée proof_envelope.json absente")
        ProofBundleContents(
            envelopeJson = finalEnvelope,
            manifestBytes = manifestBytes,
            journalBytes = journalBytes,
            assets = assets,
            timestamps = timestamps,
        )
    }

    fun isSafeZipPath(path: String): Boolean {
        if (path.isBlank()) return false
        if (path.startsWith('/') || path.startsWith('\\')) return false
        if (path.contains('\\') || path.contains('\u0000')) return false
        if (path.length >= 2 && path[1] == ':') return false
        return path.split('/').none { it == "." || it == ".." || it.isEmpty() }
    }

    private fun sanitizeLeafName(raw: String): String {
        val cleaned = raw.trim().replace('\\', '/')
        require(cleaned.isNotEmpty() && !cleaned.contains('/') && cleaned != "." && cleaned != "..") {
            "Nom de fichier ZIP invalide : $raw"
        }
        return cleaned
    }

    private val REPLAY_SUBDIRS = listOf("imports/", "fonts/", "tips/")

    private fun writeEntry(zip: ZipOutputStream, entryName: String, bytes: ByteArray) {
        val entry = ZipEntry(entryName).apply { time = 0L }
        zip.putNextEntry(entry)
        zip.write(bytes)
        zip.closeEntry()
    }

    private fun writeEntryFromFile(zip: ZipOutputStream, entryName: String, file: File) {
        val entry = ZipEntry(entryName).apply { time = 0L }
        zip.putNextEntry(entry)
        file.inputStream().buffered().use { it.copyTo(zip) }
        zip.closeEntry()
    }

    private fun readBounded(zis: ZipInputStream, maxBytes: Long): ByteArray {
        val out = ByteArrayOutputStream()
        val buf = ByteArray(16 * 1024)
        var total = 0L
        while (true) {
            val n = zis.read(buf)
            if (n < 0) break
            total += n
            require(total <= maxBytes) { "Entrée ZIP trop volumineuse" }
            out.write(buf, 0, n)
        }
        return out.toByteArray()
    }
}
