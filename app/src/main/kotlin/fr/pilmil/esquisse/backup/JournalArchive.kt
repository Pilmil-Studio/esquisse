package fr.pilmil.esquisse.backup

import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.FeuilletMeta
import fr.pilmil.esquisse.library.GridType
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.readSheetDependencies
import fr.pilmil.esquisse.library.PaperTint
import fr.pilmil.esquisse.library.SimpleJson
import fr.pilmil.esquisse.prefs.FontCatalog
import fr.pilmil.esquisse.prefs.SfntCheck
import fr.pilmil.esquisse.prefs.SfntValidator
import java.io.BufferedInputStream
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.FilterInputStream
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.UUID
import java.util.zip.CRC32
import java.util.zip.ZipEntry
import java.util.zip.ZipException
import java.util.zip.ZipInputStream
import java.util.zip.ZipOutputStream

/**
 * Archive « journal seul » (`.esqj`) : un zip qui permet de rejouer le dessin trait par trait sans les tuiles.
 *
 * Contenu : `manifest.json` (format, version, taille de toile, nombre d'étapes), `meta.json` (titre, papier, grille),
 * `journal.bin` (copie du journal du moteur), `assets/import_<seq>.png` (images importées que le journal référence) et
 * `fonts/<identifiant>` (polices des calques texte que le journal référence).
 * Le journal du moteur est conservé depuis la première étape (les points de contrôle n'y touchent pas) : l'archive est
 * complète, sauf pour un feuillet dont le dessin de départ vient d'une importation ORA / PSD (voir
 * [FeuilletMeta.importedBase]).
 */
class JournalArchiveException(
    val reason: Reason,
    message: String,
    cause: Throwable? = null,
) : Exception(message, cause) {
    enum class Reason {
        /** Aucune étape à archiver, ou archive sans étape. */
        EMPTY,

        /** Le dessin de départ n'est pas dans le journal (feuillet issu d'un ORA / PSD). */
        BASE_NOT_IN_JOURNAL,
        LINKED_LAYERS,

        /** Un calque texte attend une police absente du feuillet : l'archive le restaurerait vide. */
        MISSING_FONT,
        TOO_LARGE,
        UNSUPPORTED_VERSION,
        CORRUPTED,

        /** La toile de l'archive dépasse ce que cet appareil peut afficher. */
        CANVAS_UNSUPPORTED,
        IO,
    }
}

object JournalArchiveFormat {
    const val FORMAT_ID: String = "esquisse-journal"
    const val FORMAT_VERSION: Int = 1
    const val EXTENSION: String = ".esqj"

    const val MANIFEST_ENTRY: String = "manifest.json"
    const val META_ENTRY: String = "meta.json"
    const val JOURNAL_ENTRY: String = "journal.bin"
    const val STATE_FILE: String = "state.bin"
    const val ASSETS_DIR: String = "assets"
    const val FONTS_DIR: String = "fonts"

    private const val MIB: Long = 1024L * 1024L
    const val MAX_ARCHIVE_BYTES: Long = 256L * MIB
    const val MAX_JOURNAL_BYTES: Long = 128L * MIB
    const val MAX_ASSET_BYTES: Long = 48L * MIB
    const val MAX_TOTAL_BYTES: Long = 320L * MIB
    const val MAX_SMALL_ENTRY_BYTES: Long = 64L * 1024L
    const val MAX_ENTRIES: Int = 512
    const val MAX_FONT_BYTES: Long = FontCatalog.MAX_FONT_BYTES
    const val MAX_FONTS: Int = 32
    const val MAX_RECORD_BODY_BYTES: Long = 64L * MIB
    const val MIN_CANVAS_SIDE: Int = 256
    const val MAX_CANVAS_SIDE: Int = 16384
    const val MAX_STEPS: Int = 50_000_000

    private val ASSET_PATH = Regex("assets/import_[0-9]{1,12}\\.png")

    /** Chemin d'asset tel que l'écrit le moteur (`assets/import_<seq>.png`) : jamais de `..`, de `/` initial ni de `\`. */
    fun isAssetPath(path: String): Boolean = ASSET_PATH.matches(path)

    private val DETACHED_TILE_PATH = Regex("assets/detach_[0-9]{1,20}\\.tiles")

    fun isDetachedTilePath(path: String): Boolean = DETACHED_TILE_PATH.matches(path)

    private val FONT_PATH = Regex("fonts/[A-Za-z0-9_-][A-Za-z0-9._-]{0,58}\\.(ttf|otf|ttc)")

    fun isFontPath(path: String): Boolean = FONT_PATH.matches(path) && ".." !in path

    /** Liste blanche des noms d'entrées zip : tout le reste est refusé (anti zip slip). */
    fun isValidEntryName(name: String): Boolean =
        name == MANIFEST_ENTRY || name == META_ENTRY || name == JOURNAL_ENTRY ||
            isAssetPath(name) || isDetachedTilePath(name) || isFontPath(name) || (name.endsWith(".indices") && isAssetPath(name.removeSuffix(".indices")))

    fun isValidCanvas(width: Int, height: Int): Boolean =
        width in MIN_CANVAS_SIDE..MAX_CANVAS_SIDE && height in MIN_CANVAS_SIDE..MAX_CANVAS_SIDE

    /** `Esquisse_<titre>_<aaaammjj>.esqj`, titre réduit à des lettres et chiffres. */
    fun fileName(title: String, nowMs: Long): String {
        val slug = title.trim()
            .replace(Regex("[^\\p{L}\\p{N}]+"), "_")
            .trim('_')
            .take(40)
            .trim('_')
            .ifEmpty { "feuillet" }
        val date = SimpleDateFormat("yyyyMMdd", Locale.ROOT).format(Date(nowMs))
        return "Esquisse_${slug}_$date$EXTENSION"
    }
}

/** `manifest.json` : identifie le format et donne de quoi valider l'archive avant tout rejeu. */
data class JournalManifest(
    val canvasWidth: Int,
    val canvasHeight: Int,
    val steps: Int,
    val createdAtMs: Long = 0L,
    val formatVersion: Int = JournalArchiveFormat.FORMAT_VERSION,
    /** Polices que l'archive doit contenir ; vide pour un dessin sans texte et pour les archives d'avant. */
    val fonts: List<String> = emptyList(),
) {
    fun toJson(): String = SimpleJson.formatObject(
        linkedMapOf<String, Any?>(
            "format" to JournalArchiveFormat.FORMAT_ID,
            "version" to formatVersion,
            "canvas" to linkedMapOf<String, Any?>("width" to canvasWidth, "height" to canvasHeight),
            "steps" to steps,
            "createdAtMs" to createdAtMs,
        ).apply { if (fonts.isNotEmpty()) put("fonts", fonts) },
    )

    companion object {
        /** Lit et valide un manifeste ; lève [JournalArchiveException] (CORRUPTED, UNSUPPORTED_VERSION, CANVAS_UNSUPPORTED, EMPTY). */
        fun parse(text: String): JournalManifest {
            val root = SimpleJson.parseObjectOrNull(text) ?: throw corrupted("Manifeste illisible")
            if (root["format"] != JournalArchiveFormat.FORMAT_ID) throw corrupted("Format d'archive inconnu")
            val version = intOf(root["version"]) ?: throw corrupted("Version absente")
            if (version > JournalArchiveFormat.FORMAT_VERSION) {
                throw JournalArchiveException(
                    JournalArchiveException.Reason.UNSUPPORTED_VERSION,
                    "Version d'archive non prise en charge : $version",
                )
            }
            if (version < 1) throw corrupted("Version invalide")
            val canvas = root["canvas"] as? Map<*, *> ?: throw corrupted("Taille de toile absente")
            val w = intOf(canvas["width"]) ?: throw corrupted("Largeur de toile invalide")
            val h = intOf(canvas["height"]) ?: throw corrupted("Hauteur de toile invalide")
            if (!JournalArchiveFormat.isValidCanvas(w, h)) {
                throw JournalArchiveException(
                    JournalArchiveException.Reason.CANVAS_UNSUPPORTED,
                    "Taille de toile hors limites : ${w}x$h",
                )
            }
            val steps = intOf(root["steps"]) ?: throw corrupted("Nombre d'étapes invalide")
            if (steps < 0 || steps > JournalArchiveFormat.MAX_STEPS) throw corrupted("Nombre d'étapes hors limites")
            val fonts = when (val raw = root["fonts"]) {
                null -> emptyList()
                is List<*> -> raw.map { entry ->
                    (entry as? String)?.takeIf(JournalArchiveFormat::isFontPath) ?: throw corrupted("Police annoncée invalide")
                }
                else -> throw corrupted("Liste des polices invalide")
            }
            if (fonts.size > JournalArchiveFormat.MAX_FONTS) throw corrupted("Trop de polices annoncées")
            // Le moteur ne compte pas les calques texte comme des étapes : un dessin fait de texte seul en a zéro.
            if (steps == 0 && fonts.isEmpty()) {
                throw JournalArchiveException(JournalArchiveException.Reason.EMPTY, "Archive sans étape")
            }
            val created = (root["createdAtMs"] as? Number)?.toLong() ?: 0L
            return JournalManifest(w, h, steps, created, version, fonts)
        }

        private fun intOf(v: Any?): Int? = when (v) {
            is Int -> v
            is Long -> if (v >= Int.MIN_VALUE.toLong() && v <= Int.MAX_VALUE.toLong()) v.toInt() else null
            else -> null
        }

        private fun corrupted(message: String) =
            JournalArchiveException(JournalArchiveException.Reason.CORRUPTED, message)
    }
}

/**
 * Résultat de l'analyse d'un `journal.bin`.
 *
 * @property validEnd fin du préfixe d'enregistrements sains (octets).
 * @property cleanEnd fin du préfixe sans trait ouvert (un trait en cours d'écriture est exclu).
 * @property steps nombre d'étapes complètes, au sens du moteur (`countJournalSteps`).
 * @property assetPaths chemins d'images importées référencés par les enregistrements IMPORT.
 * @property fontPaths polices des calques texte (`fonts/<identifiant>`) référencées par les enregistrements TEXT_LAYER.
 */
class JournalScan(
    val validEnd: Long,
    val cleanEnd: Long,
    val records: Int,
    val steps: Int,
    val assetPaths: Set<String>,
    val fontPaths: Set<String> = emptySet(),
)

/**
 * Relecture en Kotlin du cadrage du journal : `[len u32][type u8][seq u64][charge utile][crc32 u32]`, petit-boutiste,
 * CRC calculé sur `type + seq + charge utile` (voir `engine/src/doc/journal.cpp`). S'arrête au premier
 * enregistrement coupé, au CRC faux ou à une séquence non croissante, comme le lecteur du moteur.
 */
object JournalScanner {
    private const val RECORD_MIN_BODY = 9 // type + seq
    private const val TYPE_STROKE_BEGIN = 1
    private const val TYPE_STROKE_END = 3
    private const val TYPE_STROKE_CANCEL = 4
    private const val TYPE_UNDO = 5
    private const val TYPE_REDO = 6
    private const val TYPE_LAYER_OP = 7
    private const val TYPE_FILL = 8
    private const val TYPE_IMPORT = 9
    private const val TYPE_TRANSFORM = 10
    private const val TYPE_LIQUIFY = 21
    private const val TYPE_TEXT_LAYER = 23
    private const val TYPE_VECTOR_OP = 27
    private const val TYPE_PROVENANCE_GENESIS = 28
    private const val TYPE_PROVENANCE_SESSION = 29
    private const val TYPE_MAX = TYPE_PROVENANCE_SESSION

    @Throws(IOException::class)
    fun scan(file: File): JournalScan = FileInputStream(file).use { scan(it, file.length()) }

    /** @param totalBytes taille du flux, pour refuser un enregistrement qui déborde. */
    @Throws(IOException::class)
    fun scan(input: InputStream, totalBytes: Long): JournalScan {
        val stream = if (input is BufferedInputStream) input else BufferedInputStream(input, 64 * 1024)
        val head = ByteArray(4)
        var offset = 0L
        var cleanEnd = 0L
        var inStroke = false
        var lastSeq = 0L
        var records = 0
        var steps = 0
        val assets = LinkedHashSet<String>()
        val fonts = LinkedHashSet<String>()

        while (true) {
            if (readFully(stream, head, 4) < 4) break
            val len = u32(head, 0)
            if (len < RECORD_MIN_BODY || len > JournalArchiveFormat.MAX_RECORD_BODY_BYTES) break
            if (offset + 8L + len > totalBytes) break
            val body = ByteArray(len.toInt())
            if (readFully(stream, body, body.size) < body.size) break
            if (readFully(stream, head, 4) < 4) break
            val crc = CRC32().apply { update(body, 0, body.size) }.value
            if (crc != u32(head, 0)) break
            val type = body[0].toInt() and 0xFF
            if (type < TYPE_STROKE_BEGIN || type > TYPE_MAX) break
            val seq = u64(body, 1)
            if (seq <= lastSeq) break
            lastSeq = seq

            when (type) {
                TYPE_STROKE_BEGIN -> inStroke = true
                TYPE_STROKE_END -> if (inStroke) {
                    inStroke = false
                    steps++
                }
                TYPE_STROKE_CANCEL -> inStroke = false
                TYPE_UNDO, TYPE_REDO, TYPE_LAYER_OP, TYPE_FILL -> {
                    inStroke = false
                    steps++
                    if (type == TYPE_LAYER_OP) detachedTileAssetPath(body)?.let(assets::add)
                }
                TYPE_TEXT_LAYER -> {
                    fontPath(body)?.let(fonts::add)
                    if (fonts.size > JournalArchiveFormat.MAX_FONTS) {
                        throw JournalArchiveException(JournalArchiveException.Reason.TOO_LARGE, "Trop de polices")
                    }
                }
                // Comme `isCompletedStepRecord` du moteur : 22 à 26 ne terminent pas d'étape.
                in TYPE_TRANSFORM..TYPE_LIQUIFY, TYPE_VECTOR_OP -> {
                    inStroke = false
                    steps++
                }
                TYPE_IMPORT -> {
                    inStroke = false
                    steps++
                    assets.add(importAssetPath(body))
                    if (assets.size > JournalArchiveFormat.MAX_ENTRIES) {
                        throw JournalArchiveException(JournalArchiveException.Reason.TOO_LARGE, "Trop d'images importées")
                    }
                }
                TYPE_PROVENANCE_GENESIS, TYPE_PROVENANCE_SESSION -> {
                    // No-op graphiques : n'interrompent pas inStroke et ne comptent pas comme étapes.
                }
            }
            offset += 8L + len
            records++
            if (!inStroke) cleanEnd = offset
        }
        return JournalScan(offset, cleanEnd, records, steps, assets, fonts)
    }

    /** Charge utile IMPORT : `version u8, layerId u32, insertIndex u32, mode u8, pathLen u32, path`. */
    private fun detachedTileAssetPath(body: ByteArray): String? {
        val start = RECORD_MIN_BODY
        if (body.size <= start + 1 || body[start + 1].toInt() != 25) return null
        val lengthOffset = start + 6
        if (body.size <= lengthOffset) throw badImport()
        val length = body[lengthOffset].toInt() and 0xFF
        if (length != body.size - lengthOffset - 1) throw badImport()
        val id = String(body, lengthOffset + 1, length, Charsets.US_ASCII)
        val path = "assets/detach_$id.tiles"
        if (!JournalArchiveFormat.isDetachedTilePath(path)) throw badImport()
        return path
    }

    /**
     * Charge utile TEXT_LAYER : `version u8, op u8, calque u32, parent u32, index u32, x, y, taille, angle f32,
     * couleur u32, alignement u32, longueur u32, police`. Un nom que le moteur refuse n'a pas de fichier à emporter.
     */
    private fun fontPath(body: ByteArray): String? {
        val lengthOffset = RECORD_MIN_BODY + 38
        if (body.size < lengthOffset + 4) return null
        val length = u32(body, lengthOffset)
        if (length <= 0L || length > body.size - lengthOffset - 4) return null
        val id = String(body, lengthOffset + 4, length.toInt(), Charsets.UTF_8)
        return "${JournalArchiveFormat.FONTS_DIR}/$id".takeIf(JournalArchiveFormat::isFontPath)
    }

    private fun importAssetPath(body: ByteArray): String {
        val payloadStart = RECORD_MIN_BODY
        val payloadLen = body.size - payloadStart
        if (payloadLen < 14) throw badImport()
        val pathLen = u32(body, payloadStart + 10)
        val positionBytes = if (body[payloadStart].toInt() == 3) 8 else 0
        if (pathLen <= 0L || pathLen != (payloadLen - 14 - positionBytes).toLong()) throw badImport()
        val path = String(body, payloadStart + 14, pathLen.toInt(), Charsets.UTF_8)
        if (!JournalArchiveFormat.isAssetPath(path)) throw badImport()
        return path
    }

    private fun badImport() =
        JournalArchiveException(JournalArchiveException.Reason.CORRUPTED, "Enregistrement d'import invalide")

    private fun readFully(input: InputStream, dst: ByteArray, len: Int): Int {
        var total = 0
        while (total < len) {
            val n = input.read(dst, total, len - total)
            if (n < 0) break
            total += n
        }
        return total
    }

    private fun u32(b: ByteArray, off: Int): Long =
        (b[off].toLong() and 0xFF) or
            ((b[off + 1].toLong() and 0xFF) shl 8) or
            ((b[off + 2].toLong() and 0xFF) shl 16) or
            ((b[off + 3].toLong() and 0xFF) shl 24)

    private fun u64(b: ByteArray, off: Int): Long = u32(b, off) or (u32(b, off + 4) shl 32)
}

/** Écriture d'une archive `.esqj` depuis le dossier d'un feuillet. */
object JournalArchiveWriter {
    /**
     * Écrit l'archive du feuillet [feuilletDir] dans [output] (non fermé). [canvasWidth] et [canvasHeight] sont la
     * taille de toile réelle du moteur. Seul le préfixe sain du journal est copié (fin coupée et trait en cours exclus).
     */
    fun export(
        feuilletDir: File,
        meta: FeuilletMeta,
        canvasWidth: Int,
        canvasHeight: Int,
        output: OutputStream,
        nowMs: Long = System.currentTimeMillis(),
        sheetDependencies: (File) -> Set<String> = ::readSheetDependencies,
    ): JournalManifest {
        // L'archive n'emporte qu'un feuillet : la source d'un lien actif manquerait.
        if (sheetDependencies(feuilletDir).isNotEmpty()) {
            throw JournalArchiveException(
                JournalArchiveException.Reason.LINKED_LAYERS,
                "Un calque est lié à un autre feuillet",
            )
        }
        if (meta.importedBase) {
            throw JournalArchiveException(
                JournalArchiveException.Reason.BASE_NOT_IN_JOURNAL,
                "Le dessin de départ vient d'une importation ORA / PSD : il n'est pas dans le journal",
            )
        }
        if (!JournalArchiveFormat.isValidCanvas(canvasWidth, canvasHeight)) {
            throw JournalArchiveException(
                JournalArchiveException.Reason.CANVAS_UNSUPPORTED,
                "Taille de toile hors limites : ${canvasWidth}x$canvasHeight",
            )
        }
        val journal = File(feuilletDir, JournalArchiveFormat.JOURNAL_ENTRY)
        if (!journal.isFile || journal.length() == 0L) {
            throw JournalArchiveException(JournalArchiveException.Reason.EMPTY, "Journal vide")
        }
        val scan = try {
            JournalScanner.scan(journal)
        } catch (e: IOException) {
            throw JournalArchiveException(JournalArchiveException.Reason.IO, "Lecture du journal impossible", e)
        }
        if ((scan.steps <= 0 && scan.fontPaths.isEmpty()) || scan.cleanEnd <= 0L) {
            throw JournalArchiveException(JournalArchiveException.Reason.EMPTY, "Aucune étape à archiver")
        }
        if (scan.cleanEnd > JournalArchiveFormat.MAX_JOURNAL_BYTES) {
            throw JournalArchiveException(JournalArchiveException.Reason.TOO_LARGE, "Journal trop volumineux")
        }

        val assetPaths = scan.assetPaths.sorted().flatMap { path ->
            val indices = "$path.indices"
            listOf(path, indices).filter { it == path || File(feuilletDir, it).isFile }
        }
        val fonts = scan.fontPaths.sorted().map { it to File(feuilletDir, it) }
        fonts.firstOrNull { !it.second.isFile }?.let { (path, _) ->
            throw JournalArchiveException(JournalArchiveException.Reason.MISSING_FONT, "Police absente : $path")
        }
        if (fonts.any { it.second.length() > JournalArchiveFormat.MAX_FONT_BYTES }) {
            throw JournalArchiveException(JournalArchiveException.Reason.TOO_LARGE, "Police trop grosse")
        }
        if (assetPaths.size + fonts.size + 3 > JournalArchiveFormat.MAX_ENTRIES) {
            throw JournalArchiveException(JournalArchiveException.Reason.TOO_LARGE, "Trop d’entrées")
        }
        val assets = assetPaths.map { path ->
            val f = File(feuilletDir, path)
            if (!f.isFile) {
                throw JournalArchiveException(
                    JournalArchiveException.Reason.CORRUPTED,
                    "Image importée absente : $path",
                )
            }
            if (f.length() > JournalArchiveFormat.MAX_ASSET_BYTES) {
                throw JournalArchiveException(JournalArchiveException.Reason.TOO_LARGE, "Image importée trop grosse")
            }
            path to f
        }
        val total = scan.cleanEnd + (assets + fonts).sumOf { it.second.length() }
        if (total > JournalArchiveFormat.MAX_TOTAL_BYTES) {
            throw JournalArchiveException(JournalArchiveException.Reason.TOO_LARGE, "Archive trop volumineuse")
        }

        val manifest = JournalManifest(canvasWidth, canvasHeight, scan.steps, nowMs, fonts = fonts.map { it.first })
        val metaJson = SimpleJson.formatObject(
            linkedMapOf<String, Any?>(
                "title" to meta.title,
                "paperColorArgb" to meta.paperColorArgb,
                "gridType" to meta.gridType.engineCode,
                "widthPx" to canvasWidth,
                "heightPx" to canvasHeight,
                "physicalPaper" to meta.physicalPaper?.let {
                    mapOf("widthMm" to it.widthMm, "heightMm" to it.heightMm, "dpi" to it.dpi)
                },
            ),
        )
        try {
            val zip = ZipOutputStream(output)
            putBytes(zip, JournalArchiveFormat.MANIFEST_ENTRY, manifest.toJson().toByteArray(Charsets.UTF_8))
            putBytes(zip, JournalArchiveFormat.META_ENTRY, metaJson.toByteArray(Charsets.UTF_8))
            zip.putNextEntry(ZipEntry(JournalArchiveFormat.JOURNAL_ENTRY))
            copyPrefix(journal, scan.cleanEnd, zip)
            zip.closeEntry()
            for ((path, file) in assets + fonts) {
                zip.putNextEntry(ZipEntry(path))
                FileInputStream(file).use { it.copyTo(zip) }
                zip.closeEntry()
            }
            zip.finish()
            zip.flush()
        } catch (e: IOException) {
            throw JournalArchiveException(JournalArchiveException.Reason.IO, "Écriture de l'archive impossible", e)
        }
        return manifest
    }

    private fun putBytes(zip: ZipOutputStream, name: String, bytes: ByteArray) {
        zip.putNextEntry(ZipEntry(name))
        zip.write(bytes)
        zip.closeEntry()
    }

    private fun copyPrefix(file: File, count: Long, out: OutputStream) {
        val buf = ByteArray(64 * 1024)
        var remaining = count
        FileInputStream(file).use { input ->
            while (remaining > 0L) {
                val n = input.read(buf, 0, minOf(buf.size.toLong(), remaining).toInt())
                if (n < 0) throw IOException("Journal plus court que prévu")
                out.write(buf, 0, n)
                remaining -= n.toLong()
            }
        }
    }
}

/**
 * Import d'une archive `.esqj` : validation stricte puis création d'un **nouveau** feuillet (jamais d'écrasement)
 * qui ne contient que `meta.json`, `journal.bin`, `assets/` et un `state.bin` vierge ([InitialDocState]).
 * Le moteur reconstruit le dessin par rejeu au premier `es_doc_open`.
 *
 * Les plafonds sont des paramètres pour pouvoir les réduire dans les tests.
 */
class JournalArchiveReader(
    private val repository: LibraryRepository,
    private val maxArchiveBytes: Long = JournalArchiveFormat.MAX_ARCHIVE_BYTES,
    private val maxJournalBytes: Long = JournalArchiveFormat.MAX_JOURNAL_BYTES,
    private val maxAssetBytes: Long = JournalArchiveFormat.MAX_ASSET_BYTES,
    private val maxTotalBytes: Long = JournalArchiveFormat.MAX_TOTAL_BYTES,
) {
    /**
     * @param canvasAccepted `true` si la toile (largeur, hauteur) est utilisable telle quelle sur cet appareil
     *   (le rejeu suppose exactement les mêmes coordonnées : pas de redimensionnement).
     * @param titleSuffix ajouté entre parenthèses au titre du feuillet créé.
     */
    fun importInto(
        carnetId: String,
        input: InputStream,
        titleSuffix: String,
        canvasAccepted: (width: Int, height: Int) -> Boolean,
    ): FeuilletEntry {
        val carnetDir = File(repository.carnetsRoot, carnetId)
        if (!carnetDir.isDirectory) {
            throw JournalArchiveException(JournalArchiveException.Reason.IO, "Carnet introuvable")
        }
        val staging = File(carnetDir, ".esqj-${UUID.randomUUID()}")
        if (!staging.mkdirs()) {
            throw JournalArchiveException(JournalArchiveException.Reason.IO, "Dossier temporaire impossible")
        }
        try {
            extract(input, staging)
            return materialize(carnetId, staging, titleSuffix, canvasAccepted)
        } catch (e: JournalArchiveException) {
            throw e
        } catch (e: ZipException) {
            throw JournalArchiveException(JournalArchiveException.Reason.CORRUPTED, "Archive illisible", e)
        } catch (e: IOException) {
            throw JournalArchiveException(JournalArchiveException.Reason.IO, "Lecture de l'archive impossible", e)
        } finally {
            staging.deleteRecursively()
        }
    }

    /**
     * Extrait dans [staging], vide, la copie reçue d'un pair pour la fusion (specs/evolutions/23) : un dossier de
     * document, sans créer de feuillet. Renvoie le titre du feuillet du pair.
     */
    fun unpackPeer(input: InputStream, staging: File, canvasAccepted: (width: Int, height: Int) -> Boolean): String {
        try {
            extract(input, staging)
            val checked = validate(staging, canvasAccepted)
            LibraryRepository.atomicWriteBytes(
                File(staging, JournalArchiveFormat.STATE_FILE),
                InitialDocState.bytes(checked.manifest.canvasWidth, checked.manifest.canvasHeight),
            )
            return titleOf(checked.meta)
        } catch (e: ZipException) {
            throw JournalArchiveException(JournalArchiveException.Reason.CORRUPTED, "Archive illisible", e)
        } catch (e: IOException) {
            throw JournalArchiveException(JournalArchiveException.Reason.IO, "Lecture de l'archive impossible", e)
        }
    }

    private class Checked(val manifest: JournalManifest, val scan: JournalScan, val meta: Map<*, *>)

    private fun titleOf(meta: Map<*, *>): String = (meta["title"] as? String)
        ?.filter { !it.isISOControl() }?.trim()?.take(80)?.takeIf { it.isNotEmpty() }
        ?: LibraryRepository.DEFAULT_FEUILLET_TITLE

    /** Décompresse dans [staging] (jamais ailleurs) en comptant les octets réellement lus. */
    private fun extract(input: InputStream, staging: File) {
        val zip = ZipInputStream(BoundedInputStream(input, maxArchiveBytes))
        val root = staging.canonicalFile.toPath()
        val seen = HashSet<String>()
        val buf = ByteArray(64 * 1024)
        var total = 0L
        while (true) {
            val entry = zip.nextEntry ?: break
            val name = entry.name
            if (entry.isDirectory) {
                val known = name == "${JournalArchiveFormat.ASSETS_DIR}/" || name == "${JournalArchiveFormat.FONTS_DIR}/"
                // Des données sous un nom de dossier seraient décompressées hors de tout quota au passage à la suite.
                if (!known || !seen.add(name) || zip.read() >= 0) throw corrupted("Entrée non autorisée")
                continue
            }
            if (!JournalArchiveFormat.isValidEntryName(name)) {
                throw corrupted("Entrée non autorisée : ${name.take(80)}")
            }
            if (!seen.add(name)) throw corrupted("Entrée en double : $name")
            if (seen.size > JournalArchiveFormat.MAX_ENTRIES ||
                seen.count(JournalArchiveFormat::isFontPath) > JournalArchiveFormat.MAX_FONTS
            ) {
                throw JournalArchiveException(JournalArchiveException.Reason.TOO_LARGE, "Trop d'entrées")
            }
            val limit = when (name) {
                JournalArchiveFormat.MANIFEST_ENTRY, JournalArchiveFormat.META_ENTRY ->
                    JournalArchiveFormat.MAX_SMALL_ENTRY_BYTES
                JournalArchiveFormat.JOURNAL_ENTRY -> maxJournalBytes
                else -> if (JournalArchiveFormat.isFontPath(name)) JournalArchiveFormat.MAX_FONT_BYTES else maxAssetBytes
            }
            val target = File(staging, name)
            if (!target.canonicalFile.toPath().startsWith(root)) throw corrupted("Chemin hors périmètre")
            target.parentFile?.mkdirs()
            var written = 0L
            FileOutputStream(target).use { out ->
                while (true) {
                    val n = zip.read(buf)
                    if (n < 0) break
                    written += n.toLong()
                    total += n.toLong()
                    if (written > limit || total > maxTotalBytes) {
                        throw JournalArchiveException(JournalArchiveException.Reason.TOO_LARGE, "Archive trop volumineuse")
                    }
                    out.write(buf, 0, n)
                }
            }
        }
    }

    private fun validate(staging: File, canvasAccepted: (Int, Int) -> Boolean): Checked {
        val manifestFile = File(staging, JournalArchiveFormat.MANIFEST_ENTRY)
        val metaFile = File(staging, JournalArchiveFormat.META_ENTRY)
        val journalFile = File(staging, JournalArchiveFormat.JOURNAL_ENTRY)
        if (!manifestFile.isFile || !metaFile.isFile || !journalFile.isFile) {
            throw corrupted("Archive incomplète (manifest.json, meta.json ou journal.bin absent)")
        }
        val manifest = JournalManifest.parse(manifestFile.readText(Charsets.UTF_8))
        if (!canvasAccepted(manifest.canvasWidth, manifest.canvasHeight)) {
            throw JournalArchiveException(
                JournalArchiveException.Reason.CANVAS_UNSUPPORTED,
                "Toile ${manifest.canvasWidth}x${manifest.canvasHeight} non prise en charge",
            )
        }

        val scan = JournalScanner.scan(journalFile)
        if (scan.validEnd != journalFile.length() || scan.cleanEnd != scan.validEnd) {
            throw corrupted("Journal tronqué ou corrompu")
        }
        if (scan.steps <= 0 && scan.fontPaths.isEmpty()) {
            throw JournalArchiveException(JournalArchiveException.Reason.EMPTY, "Archive sans étape")
        }
        if (scan.steps != manifest.steps) throw corrupted("Nombre d'étapes incohérent")
        for (path in scan.assetPaths) {
            val asset = File(staging, path)
            if (!asset.isFile) throw corrupted("Image importée absente : $path")
            if (JournalArchiveFormat.isAssetPath(path) && !hasPngSignature(asset)) throw corrupted("Image importée invalide : $path")
        }

        if (manifest.fonts.isNotEmpty()) {
            if (manifest.fonts.toSet() != scan.fontPaths) throw corrupted("Polices annoncées incohérentes")
            manifest.fonts.firstOrNull { !File(staging, it).isFile }?.let { throw corrupted("Police absente : $it") }
        }
        // Sans annonce (archive d'avant), une police absente laisse son calque vide, comme à l'époque.
        val fonts = scan.fontPaths.filter { File(staging, it).isFile }
        // `stb_truetype` ne vérifie pas les bornes : une police venue d'ailleurs passe le même contrôle qu'à l'import.
        for (path in fonts) {
            if (SfntValidator.check(File(staging, path)) !is SfntCheck.Valid) throw corrupted("Police invalide : $path")
        }

        val metaMap = SimpleJson.parseObjectOrNull(metaFile.readText(Charsets.UTF_8))
            ?: throw corrupted("meta.json illisible")
        return Checked(manifest, scan, metaMap)
    }

    private fun materialize(
        carnetId: String,
        staging: File,
        titleSuffix: String,
        canvasAccepted: (Int, Int) -> Boolean,
    ): FeuilletEntry {
        val checked = validate(staging, canvasAccepted)
        val manifest = checked.manifest
        val scan = checked.scan
        val metaMap = checked.meta
        val journalFile = File(staging, JournalArchiveFormat.JOURNAL_ENTRY)
        val title = titleOf(metaMap)
        val paper = (metaMap["paperColorArgb"] as? Number)?.toLong()?.toInt() ?: PaperTint.DEFAULT.argb
        val grid = GridType.fromCode((metaMap["gridType"] as? Number)?.toInt() ?: 0)

        val sheet = repository.createFeuillet(
            carnetId = carnetId,
            title = "$title ($titleSuffix)",
            paperColorArgb = paper,
            gridType = grid,
            widthPx = manifest.canvasWidth,
            heightPx = manifest.canvasHeight,
            physicalPaper = (metaMap["physicalPaper"] as? Map<*, *>)?.let {
                fr.pilmil.esquisse.engine.PaperFormat(
                    (it["widthMm"] as? Number)?.toDouble() ?: return@let null,
                    (it["heightMm"] as? Number)?.toDouble() ?: return@let null,
                    (it["dpi"] as? Number)?.toInt() ?: return@let null,
                )
            },
        ) ?: throw JournalArchiveException(JournalArchiveException.Reason.IO, "Création du feuillet impossible")

        try {
            moveFile(journalFile, File(sheet.dir, JournalArchiveFormat.JOURNAL_ENTRY))
            for (path in scan.assetPaths) {
                val dst = File(sheet.dir, path)
                dst.parentFile?.mkdirs()
                moveFile(File(staging, path), dst)
                val indices = File(staging, "$path.indices")
                if (indices.isFile) moveFile(indices, File(sheet.dir, "$path.indices"))
            }
            for (path in scan.fontPaths.filter { File(staging, it).isFile }) {
                val dst = File(sheet.dir, path)
                dst.parentFile?.mkdirs()
                moveFile(File(staging, path), dst)
            }
            // En dernier : sans state.bin, le moteur ne rejoue rien (voir InitialDocState).
            LibraryRepository.atomicWriteBytes(
                File(sheet.dir, JournalArchiveFormat.STATE_FILE),
                InitialDocState.bytes(manifest.canvasWidth, manifest.canvasHeight),
            )
        } catch (e: Exception) {
            repository.deleteFeuillet(carnetId, sheet.meta.id)
            throw e as? JournalArchiveException
                ?: JournalArchiveException(JournalArchiveException.Reason.IO, "Écriture du feuillet impossible", e)
        }
        return repository.findFeuillet(carnetId, sheet.meta.id) ?: sheet
    }

    private fun hasPngSignature(file: File): Boolean {
        val sig = ByteArray(8)
        val n = FileInputStream(file).use { it.read(sig) }
        return n == 8 && sig.contentEquals(PNG_SIGNATURE)
    }

    private fun moveFile(src: File, dst: File) {
        try {
            Files.move(src.toPath(), dst.toPath(), StandardCopyOption.REPLACE_EXISTING)
        } catch (e: IOException) {
            src.copyTo(dst, overwrite = true)
            src.delete()
        }
    }

    private fun corrupted(message: String) =
        JournalArchiveException(JournalArchiveException.Reason.CORRUPTED, message)

    /** Lève TOO_LARGE dès que le flux compressé dépasse [max] octets. */
    private class BoundedInputStream(input: InputStream, private val max: Long) : FilterInputStream(input) {
        private var count = 0L

        override fun read(): Int {
            val b = super.read()
            if (b >= 0) add(1L)
            return b
        }

        override fun read(b: ByteArray, off: Int, len: Int): Int {
            val n = super.read(b, off, len)
            if (n > 0) add(n.toLong())
            return n
        }

        private fun add(n: Long) {
            count += n
            if (count > max) {
                throw JournalArchiveException(JournalArchiveException.Reason.TOO_LARGE, "Archive trop volumineuse")
            }
        }
    }

    private companion object {
        val PNG_SIGNATURE = byteArrayOf(0x89.toByte(), 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A)
    }
}
