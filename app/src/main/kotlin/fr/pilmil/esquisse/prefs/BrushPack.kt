package fr.pilmil.esquisse.prefs

import fr.pilmil.esquisse.engine.BrushDynamics
import fr.pilmil.esquisse.engine.BrushTipBitmap
import fr.pilmil.esquisse.library.SimpleJson
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.util.UUID
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream
import java.util.zip.ZipOutputStream

/** Brosse lue dans un fichier, pas encore ajoutée ; [tip] est sa pointe bitmap, si elle en a une. */
class BrushCandidate(val brush: CustomBrush, val tip: BrushTipBitmap?)

/**
 * @property brushes bibliothèque complète après l'ajout.
 * @property libraryFull des brosses ont été laissées de côté : plus de place pour une brosse ou une pointe.
 * @property saveFailed l'écriture a échoué ; rien n'a été ajouté.
 */
data class BrushInstall(
    val added: List<CustomBrush>,
    val brushes: List<CustomBrush>,
    val libraryFull: Boolean = false,
    val saveFailed: Boolean = false,
)

object BrushInstaller {
    /**
     * Ajoute les brosses tant qu'il reste de la place. Les brosses existantes ne changent pas ; les pointes écrites sont
     * retirées si la bibliothèque ne peut pas être enregistrée.
     */
    fun install(candidates: List<BrushCandidate>, tips: BrushTipStore, store: CustomBrushStore): BrushInstall {
        val current = store.loadAll()
        val room = (CustomBrushStore.MAX_CUSTOM_BRUSHES - current.size).coerceAtLeast(0)
        val added = ArrayList<CustomBrush>()
        val written = ArrayList<Int>()
        for (candidate in candidates.take(room)) {
            val tip = candidate.tip
            if (tip == null) {
                added += candidate.brush
                continue
            }
            val tipId = tips.save(tip.width, tip.height, tip.alpha) ?: break
            written += tipId
            val adjustment = candidate.brush.adjustment
            val dynamics = (adjustment.dynamics ?: BrushDynamics()).copy(bitmapTipId = tipId)
            added += candidate.brush.copy(adjustment = adjustment.copy(dynamics = dynamics))
        }
        val saved = added.isEmpty() || store.saveAll(current + added)
        if (!saved) written.forEach(tips::delete)
        return BrushInstall(
            added = if (saved) added else emptyList(),
            brushes = if (saved) current + added else current,
            libraryFull = added.size < candidates.size,
            saveFailed = !saved,
        )
    }
}

/**
 * Pack `.esqpack` : un zip avec `pack.json` (les réglages de chaque brosse, au format `.esqbrush`) et `tips/<n>.tip`
 * (pointes au format de [BrushTipStore]). Lu en mémoire, borné, et refusé en entier au premier défaut.
 */
object BrushPack {
    const val EXTENSION = ".esqpack"
    private const val FORMAT = "esquisse-brush-pack"
    private const val VERSION = 1
    private const val MANIFEST = "pack.json"
    private const val TIP_KEY = "fichierPointe"
    private const val MAX_MANIFEST_BYTES = 64 * 1024
    private const val MAX_TIP_BYTES = 12 + BrushTipStore.MAX_SIDE * BrushTipStore.MAX_SIDE
    private val TIP_NAME = Regex("tips/[0-9]{1,2}\\.tip")

    fun encode(brushes: List<CustomBrush>, tips: BrushTipStore): ByteArray {
        val files = ArrayList<Pair<String, ByteArray>>()
        val entries = brushes.mapIndexed { index, brush ->
            val map = checkNotNull(SimpleJson.parseObjectOrNull(CustomBrushStore.encodeEsqBrush(brush))).toMutableMap()
            val tipId = brush.adjustment.dynamics?.bitmapTipId ?: -1
            if (tipId >= 0) {
                val tip = checkNotNull(tips.load(tipId)) { "Pointe introuvable : ${brush.name}" }
                val name = "tips/$index.tip"
                files += name to BrushTipStore.encode(tip)
                map[TIP_KEY] = name
            }
            map
        }
        val manifest = SimpleJson.formatObject(mapOf("format" to FORMAT, "version" to VERSION, "brosses" to entries))
        val out = ByteArrayOutputStream()
        ZipOutputStream(out).use { zip ->
            for ((name, bytes) in listOf(MANIFEST to manifest.toByteArray(Charsets.UTF_8)) + files) {
                zip.putNextEntry(ZipEntry(name))
                zip.write(bytes)
                zip.closeEntry()
            }
        }
        return out.toByteArray()
    }

    fun looksLikePack(bytes: ByteArray): Boolean =
        bytes.size >= 4 && bytes[0] == 'P'.code.toByte() && bytes[1] == 'K'.code.toByte() &&
            bytes[2] == 3.toByte() && bytes[3] == 4.toByte()

    /** `null` si le pack est illisible, hors limites ou incohérent. */
    fun decode(bytes: ByteArray): List<BrushCandidate>? {
        val files = unzip(bytes) ?: return null
        val manifest = files[MANIFEST]?.let { SimpleJson.parseObjectOrNull(it.toString(Charsets.UTF_8)) } ?: return null
        if (manifest["format"] != FORMAT || (manifest["version"] as? Number)?.toInt() != VERSION) return null
        val entries = manifest["brosses"] as? List<*> ?: return null
        if (entries.size !in 1..CustomBrushStore.MAX_CUSTOM_BRUSHES) return null
        return entries.map { entry -> candidate(entry, files) ?: return null }
    }

    private fun candidate(entry: Any?, files: Map<String, ByteArray>): BrushCandidate? {
        val map = (entry as? Map<*, *>)?.entries?.associate { it.key.toString() to it.value } ?: return null
        val brush = CustomBrushStore.decodeEsqBrush(SimpleJson.formatObject(map)) ?: return null
        // Un identifiant de pointe n'a de sens que sur l'appareil qui l'a écrit.
        val dynamics = brush.adjustment.dynamics?.copy(bitmapTipId = -1)
        // L'identifiant du fichier est ignoré : deux entrées pareilles seraient supprimées ensemble.
        val local = brush.copy(id = UUID.randomUUID().toString(), adjustment = brush.adjustment.copy(dynamics = dynamics))
        val name = map[TIP_KEY] ?: return BrushCandidate(local, null)
        val tip = files[name]?.let { BrushTipStore.decode(-1, it) } ?: return null
        return BrushCandidate(local, tip)
    }

    private fun unzip(bytes: ByteArray): Map<String, ByteArray>? = try {
        readEntries(ZipInputStream(bytes.inputStream()))
    } catch (_: IOException) {
        null
    } catch (_: IllegalArgumentException) {
        null // nom d'entrée mal encodé
    }

    private fun readEntries(zip: ZipInputStream): Map<String, ByteArray>? {
        val files = LinkedHashMap<String, ByteArray>()
        val buffer = ByteArray(8 * 1024)
        while (true) {
            val entry = zip.nextEntry ?: return files
            val name = entry.name
            val limit = when {
                name == MANIFEST -> MAX_MANIFEST_BYTES
                TIP_NAME.matches(name) -> MAX_TIP_BYTES
                else -> return null
            }
            if (name in files || files.size > CustomBrushStore.MAX_CUSTOM_BRUSHES) return null
            val out = ByteArrayOutputStream()
            while (true) {
                val read = zip.read(buffer)
                if (read < 0) break
                if (out.size() + read > limit) return null
                out.write(buffer, 0, read)
            }
            files[name] = out.toByteArray()
        }
    }
}
