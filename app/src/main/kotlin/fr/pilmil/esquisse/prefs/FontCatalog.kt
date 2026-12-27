package fr.pilmil.esquisse.prefs

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.io.RandomAccessFile
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.security.MessageDigest
import java.util.UUID

/** Police importée ; [id] est le nom de fichier que reçoit `TextLayerInfo.fontId`. */
data class ImportedFont(val id: String, val displayName: String, val file: File, val sizeBytes: Long)

enum class FontImportError { UNREADABLE, TOO_LARGE, NOT_A_FONT, DAMAGED, STORAGE }

sealed interface FontImportResult {
    /** [alreadyPresent] : le même fichier avait déjà été importé. */
    data class Success(val font: ImportedFont, val alreadyPresent: Boolean = false) : FontImportResult
    data class Failure(val error: FontImportError) : FontImportResult
}

/**
 * Polices `.ttf`, `.otf` et `.ttc` choisies par l'utilisateur, copiées dans [dir]. Tout se passe sur l'appareil. Appels
 * bloquants : à faire hors du thread principal.
 *
 * L'identifiant dérive du contenu, donc réimporter un fichier ne le duplique pas ; il respecte ce que le moteur accepte
 * comme nom de police (63 caractères parmi `A-Z a-z 0-9 . _ -`).
 */
class FontCatalog(private val dir: File) {

    fun importFromUri(context: Context, uri: Uri): FontImportResult {
        val resolver = context.contentResolver
        val name = runCatching {
            resolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)
                ?.use { if (it.moveToFirst()) it.getString(0) else null }
        }.getOrNull() ?: uri.lastPathSegment.orEmpty()
        val input = runCatching { resolver.openInputStream(uri) }.getOrNull()
            ?: return FontImportResult.Failure(FontImportError.UNREADABLE)
        return input.use { import(it, name) }
    }

    /** Lit [input] jusqu'au bout sans le fermer. Rien n'apparaît dans le catalogue avant la fin des contrôles. */
    fun import(input: InputStream, fileName: String): FontImportResult {
        if (!dir.isDirectory && !dir.mkdirs()) return FontImportResult.Failure(FontImportError.STORAGE)
        val tmp = File(dir, ".${UUID.randomUUID()}$TMP_SUFFIX")
        try {
            val digest = MessageDigest.getInstance("SHA-256")
            copyBounded(input, tmp, digest)?.let { return FontImportResult.Failure(it) }
            val kind = when (val check = SfntValidator.check(tmp)) {
                is SfntCheck.Valid -> check.extension
                SfntCheck.NotAFont -> return FontImportResult.Failure(FontImportError.NOT_A_FONT)
                SfntCheck.Damaged -> return FontImportResult.Failure(FontImportError.DAMAGED)
            }
            val hash = digest.digest().take(HASH_BYTES).joinToString("") { "%02x".format(it) }
            findByHash(hash)?.let { return FontImportResult.Success(it, alreadyPresent = true) }
            val label = fileName.substringAfterLast('/').substringBeforeLast('.').trim().take(MAX_LABEL).ifEmpty { "Police" }
            val id = "$ID_PREFIX${slug(label)}-$hash.$kind"
            val target = File(dir, id)
            // Le nom lisible d'abord : une police présente sans lui resterait utilisable, sous son identifiant.
            labelFile(id).writeText(label, Charsets.UTF_8)
            moveInto(tmp, target)
            return FontImportResult.Success(ImportedFont(id, label, target, target.length()))
        } catch (_: IOException) {
            return FontImportResult.Failure(FontImportError.STORAGE)
        } finally {
            tmp.delete()
        }
    }

    fun list(): List<ImportedFont> =
        dir.listFiles { f -> f.isFile && isImportedId(f.name) }.orEmpty()
            .map(::describe)
            .sortedWith(compareBy(String.CASE_INSENSITIVE_ORDER, ImportedFont::displayName).thenBy { it.id })

    fun find(id: String): ImportedFont? =
        if (isImportedId(id)) File(dir, id).takeIf { it.isFile }?.let(::describe) else null

    fun delete(id: String): Boolean {
        val font = find(id) ?: return false
        labelFile(id).delete()
        return font.file.delete()
    }

    private fun findByHash(hash: String): ImportedFont? = list().firstOrNull { it.id.substringBeforeLast('.').endsWith("-$hash") }

    private fun labelFile(id: String) = File(dir, "$id$LABEL_SUFFIX")

    private fun describe(file: File): ImportedFont {
        val label = runCatching { labelFile(file.name).takeIf { it.isFile }?.readText(Charsets.UTF_8) }.getOrNull()
        val name = label?.trim()?.take(MAX_LABEL)?.ifEmpty { null } ?: file.name.removePrefix(ID_PREFIX).substringBeforeLast('-')
        return ImportedFont(file.name, name, file, file.length())
    }

    /** `null` si tout est copié. */
    private fun copyBounded(input: InputStream, target: File, digest: MessageDigest): FontImportError? {
        val buffer = ByteArray(COPY_BUFFER_BYTES)
        var total = 0L
        target.outputStream().use { out ->
            while (true) {
                val read = try {
                    input.read(buffer)
                } catch (_: IOException) {
                    return FontImportError.UNREADABLE
                }
                if (read < 0) break
                total += read
                if (total > MAX_FONT_BYTES) return FontImportError.TOO_LARGE
                digest.update(buffer, 0, read)
                out.write(buffer, 0, read)
            }
        }
        return null
    }

    companion object {
        const val DIR_NAME = "fonts"

        /** Limite du moteur (`kMaxFontBytes`) : au-delà, une police acceptée ici ne serait jamais dessinée. */
        const val MAX_FONT_BYTES: Long = 16L * 1024L * 1024L

        /** Distingue une police importée des polices livrées (`sans.ttf`…). */
        private const val ID_PREFIX = "user-"
        private const val TMP_SUFFIX = ".tmp"
        private const val LABEL_SUFFIX = ".name"
        private const val HASH_BYTES = 8
        private const val MAX_SLUG = 32
        private const val MAX_LABEL = 60
        private const val COPY_BUFFER_BYTES = 64 * 1024

        // `es_text_layer_info.font_id` : 64 octets, terminateur compris.
        private val IMPORTED_ID = Regex("user-[A-Za-z0-9_-]{1,54}\\.(ttf|otf|ttc)")
        private val ENGINE_FONT_ID = Regex("[A-Za-z0-9._-]{1,63}")

        fun isImportedId(id: String): Boolean = IMPORTED_ID.matches(id)

        /**
         * Garantit `<fontsDir>/<fontId>` et le renvoie ; [open] n'est appelé que s'il manque. L'écriture est atomique : une
         * copie interrompue n'est jamais prise pour une police. `null` si l'identifiant est refusé ou la copie impossible.
         */
        fun copyInto(fontsDir: File, fontId: String, open: () -> InputStream): File? {
            if (!ENGINE_FONT_ID.matches(fontId) || ".." in fontId) return null
            val target = File(fontsDir, fontId)
            if (target.isFile && target.length() > 0L) return target
            val tmp = File(fontsDir, ".$fontId$TMP_SUFFIX")
            return try {
                fontsDir.mkdirs()
                open().use { input -> tmp.outputStream().use { input.copyTo(it) } }
                moveInto(tmp, target)
                target
            } catch (_: IOException) {
                null
            } finally {
                tmp.delete()
            }
        }

        private fun slug(label: String): String =
            label.replace(Regex("[^A-Za-z0-9]+"), "-").trim('-').take(MAX_SLUG).trimEnd('-').ifEmpty { "police" }

        private fun moveInto(src: File, target: File) {
            try {
                Files.move(src.toPath(), target.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING)
            } catch (_: java.nio.file.AtomicMoveNotSupportedException) {
                Files.move(src.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING)
            }
        }
    }
}

internal sealed interface SfntCheck {
    data class Valid(val extension: String) : SfntCheck
    data object NotAFont : SfntCheck
    data object Damaged : SfntCheck
}

/**
 * Contrôle de structure avant de confier un fichier à `stb_truetype`, qui ne vérifie pas les bornes : signature SFNT,
 * répertoire et tables contenus dans le fichier, présence des tables nécessaires au dessin.
 */
internal object SfntValidator {
    private const val VERSION_TRUETYPE = 0x00010000
    private const val VERSION_OPENTYPE = 0x4F54544F // OTTO
    private const val VERSION_APPLE = 0x74727565 // true
    private const val VERSION_COLLECTION = 0x74746366 // ttcf
    private const val HEADER_BYTES = 12L
    private const val RECORD_BYTES = 16L
    private const val MAX_TABLES = 512
    private const val MAX_COLLECTION_FONTS = 256
    private val REQUIRED = setOf("cmap", "head", "hhea", "hmtx", "maxp")
    private val TRUETYPE_OUTLINES = setOf("glyf", "loca")

    fun check(file: File): SfntCheck = RandomAccessFile(file, "r").use { f ->
        val length = f.length()
        if (length < Int.SIZE_BYTES) return SfntCheck.NotAFont
        when (f.readInt()) {
            VERSION_TRUETYPE, VERSION_APPLE -> if (directoryIsSound(f, 0L, length)) SfntCheck.Valid("ttf") else SfntCheck.Damaged
            VERSION_OPENTYPE -> if (directoryIsSound(f, 0L, length)) SfntCheck.Valid("otf") else SfntCheck.Damaged
            VERSION_COLLECTION -> if (firstFontIsSound(f, length)) SfntCheck.Valid("ttc") else SfntCheck.Damaged
            else -> SfntCheck.NotAFont
        }
    }

    /** Le moteur ne dessine que la première police d'une collection. */
    private fun firstFontIsSound(f: RandomAccessFile, length: Long): Boolean {
        if (length < HEADER_BYTES + Int.SIZE_BYTES) return false
        f.seek(8L)
        if (f.readInt() !in 1..MAX_COLLECTION_FONTS) return false
        val offset = f.readInt().toLong() and 0xFFFFFFFFL
        if (offset + HEADER_BYTES > length) return false
        f.seek(offset)
        return f.readInt() in setOf(VERSION_TRUETYPE, VERSION_APPLE, VERSION_OPENTYPE) && directoryIsSound(f, offset, length)
    }

    private fun directoryIsSound(f: RandomAccessFile, start: Long, length: Long): Boolean {
        if (start + HEADER_BYTES > length) return false
        f.seek(start + Int.SIZE_BYTES)
        val count = f.readUnsignedShort()
        if (count !in 1..MAX_TABLES || start + HEADER_BYTES + count * RECORD_BYTES > length) return false
        f.seek(start + HEADER_BYTES)
        val tags = HashSet<String>()
        val tag = ByteArray(4)
        repeat(count) {
            f.readFully(tag)
            f.readInt() // somme de contrôle, souvent fausse dans des polices par ailleurs correctes
            val offset = f.readInt().toLong() and 0xFFFFFFFFL
            val size = f.readInt().toLong() and 0xFFFFFFFFL
            if (offset + size > length) return false
            if (size > 0L) tags += String(tag, Charsets.US_ASCII)
        }
        return tags.containsAll(REQUIRED) && (tags.containsAll(TRUETYPE_OUTLINES) || "CFF " in tags)
    }
}
