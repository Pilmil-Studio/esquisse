package fr.pilmil.esquisse.library

import fr.pilmil.esquisse.engine.PaperFormat
import java.io.File
import java.io.IOException
import java.nio.file.AtomicMoveNotSupportedException
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.UUID

data class SheetTemplateLayer(
    val name: String,
    val opacity: Float,
    /** Code moteur (`EsquisseConstants.BLEND_*`). */
    val blendMode: Int,
    val visible: Boolean,
)

data class SheetTemplate(
    val id: String,
    val name: String,
    val widthPx: Int,
    val heightPx: Int,
    /** Format physique et DPI ; `null` pour un feuillet défini en pixels. */
    val physicalPaper: PaperFormat? = null,
    val paperColorArgb: Int = PaperTint.DEFAULT.argb,
    val paperTexture: Int = PaperTexture.DRAWING.code,
    /** Intensité du grain ; < 0 : valeur par défaut. */
    val paperGrain: Float = -1f,
    /** Du calque du bas au calque du haut. */
    val layers: List<SheetTemplateLayer>,
    val createdAtMs: Long,
) {
    /** Première limite de l'appareil dépassée par ce gabarit, ou `null` s'il peut être créé. */
    fun limitExceeded(maxSide: Int, maxArea: Long, maxLayers: Int): TemplateLimit? = when {
        widthPx > maxSide || heightPx > maxSide || widthPx.toLong() * heightPx > maxArea -> TemplateLimit.CANVAS
        layers.size > maxLayers -> TemplateLimit.LAYERS
        else -> null
    }
}

enum class TemplateLimit { CANVAS, LAYERS }

/** Gabarits personnels : un fichier JSON par gabarit, pour qu'un fichier abîmé ne fasse perdre que le sien. */
class SheetTemplateStore(private val dir: File) {

    /** Gabarits lisibles, triés par nom. Les fichiers illisibles sont ignorés et laissés en place. */
    fun list(): List<SheetTemplate> =
        dir.listFiles { file -> file.isFile && file.name.endsWith(SUFFIX) }
            .orEmpty()
            .mapNotNull(::read)
            .sortedWith(compareBy(String.CASE_INSENSITIVE_ORDER, SheetTemplate::name).thenBy { it.createdAtMs })

    fun save(template: SheetTemplate): Boolean {
        val clean = template.copy(name = cleanName(template.name))
        if (!isValid(clean)) return false
        return write(fileOf(clean.id), SimpleJson.formatObject(encode(clean)))
    }

    fun rename(id: String, name: String): Boolean {
        if (!ID_PATTERN.matches(id) || cleanName(name).isEmpty()) return false
        val current = read(fileOf(id)) ?: return false
        return save(current.copy(name = name))
    }

    fun delete(id: String): Boolean = ID_PATTERN.matches(id) && fileOf(id).delete()

    private fun fileOf(id: String) = File(dir, "$id$SUFFIX")

    private fun write(target: File, content: String): Boolean {
        val tmp = File(dir, "${target.name}.${UUID.randomUUID()}.tmp")
        return try {
            dir.mkdirs()
            tmp.writeText(content, Charsets.UTF_8)
            try {
                Files.move(tmp.toPath(), target.toPath(), StandardCopyOption.ATOMIC_MOVE)
            } catch (_: AtomicMoveNotSupportedException) {
                Files.move(tmp.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING)
            }
            true
        } catch (_: IOException) {
            false
        } finally {
            tmp.delete()
        }
    }

    private fun read(file: File): SheetTemplate? {
        val text = try {
            if (file.length() > MAX_FILE_BYTES) return null
            file.readText(Charsets.UTF_8)
        } catch (_: IOException) {
            return null
        }
        val map = SimpleJson.parseObjectOrNull(text) ?: return null
        return decode(file.name.removeSuffix(SUFFIX), map)
    }

    private fun encode(t: SheetTemplate): Map<String, Any?> = buildMap {
        put("version", FORMAT_VERSION)
        put("name", t.name)
        put("widthPx", t.widthPx)
        put("heightPx", t.heightPx)
        t.physicalPaper?.let {
            put("paperWidthMm", it.widthMm)
            put("paperHeightMm", it.heightMm)
            put("paperDpi", it.dpi)
        }
        put("paperColorArgb", t.paperColorArgb)
        put("paperTexture", t.paperTexture)
        put("paperGrain", t.paperGrain.toDouble())
        put("createdAtMs", t.createdAtMs)
        put(
            "layers",
            t.layers.map {
                mapOf(
                    "name" to it.name,
                    "opacity" to it.opacity.toDouble(),
                    "blendMode" to it.blendMode,
                    "visible" to it.visible,
                )
            },
        )
    }

    private fun decode(id: String, map: Map<String, Any?>): SheetTemplate? {
        fun number(key: String) = map[key] as? Number
        val rawLayers = map["layers"] as? List<*>
        val layers = rawLayers?.mapNotNull(::decodeLayer)
        val name = map["name"] as? String
        val width = number("widthPx")?.toInt()
        val height = number("heightPx")?.toInt()
        val readable = number("version")?.toInt() == FORMAT_VERSION && name != null &&
            width != null && height != null && layers != null && layers.size == rawLayers.size
        if (!readable) return null
        val grain = number("paperGrain")?.toFloat()?.takeIf { it >= 0f }
        return SheetTemplate(
            id = id,
            name = cleanName(name.orEmpty()),
            widthPx = width ?: 0,
            heightPx = height ?: 0,
            physicalPaper = decodePhysical(map),
            paperColorArgb = number("paperColorArgb")?.toInt() ?: PaperTint.DEFAULT.argb,
            paperTexture = PaperTexture.fromCode(number("paperTexture")?.toInt() ?: 0).code,
            paperGrain = grain?.coerceAtMost(PaperTexture.MAX_GRAIN) ?: -1f,
            layers = layers.orEmpty(),
            createdAtMs = number("createdAtMs")?.toLong() ?: 0L,
        ).takeIf(::isValid)
    }

    private fun decodeLayer(item: Any?): SheetTemplateLayer? {
        val map = item as? Map<*, *> ?: return null
        val name = map["name"] as? String ?: return null
        val opacity = (map["opacity"] as? Number)?.toFloat()?.takeIf { it.isFinite() } ?: return null
        return SheetTemplateLayer(
            name = name,
            opacity = opacity.coerceIn(0f, 1f),
            blendMode = (map["blendMode"] as? Number)?.toInt()?.coerceAtLeast(0) ?: 0,
            visible = map["visible"] as? Boolean ?: true,
        )
    }

    private fun decodePhysical(map: Map<String, Any?>): PaperFormat? {
        val width = (map["paperWidthMm"] as? Number)?.toDouble() ?: return null
        val height = (map["paperHeightMm"] as? Number)?.toDouble() ?: return null
        val dpi = (map["paperDpi"] as? Number)?.toInt() ?: return null
        return PaperFormat(width, height, dpi).takeIf { it.pixels() != null }
    }

    private fun isValid(t: SheetTemplate): Boolean =
        ID_PATTERN.matches(t.id) && t.name.isNotEmpty() &&
            t.widthPx in 1..MAX_SIDE_PX && t.heightPx in 1..MAX_SIDE_PX &&
            t.layers.size in 1..MAX_LAYERS

    companion object {
        const val DIRECTORY = "sheet-templates"
        const val MAX_NAME_LENGTH = 40
        private const val PENDING_LAYERS_FILE = "template_layers.json"

        private const val FORMAT_VERSION = 1
        private const val SUFFIX = ".json"
        private const val MAX_SIDE_PX = 16_384
        private const val MAX_LAYERS = 256
        private const val MAX_FILE_BYTES = 256L * 1024
        private val ID_PATTERN = Regex("[A-Za-z0-9_-]{1,64}")

        fun cleanName(name: String): String = name.trim().take(MAX_NAME_LENGTH).trim()

        /** Enregistre les calques d'un gabarit dans le dossier du feuillet pour application à la première ouverture. */
        fun writePendingLayers(feuilletDir: File, layers: List<SheetTemplateLayer>) {
            if (layers.isEmpty()) return
            val payload = mapOf(
                "layers" to layers.map {
                    mapOf(
                        "name" to it.name,
                        "opacity" to it.opacity.toDouble(),
                        "blendMode" to it.blendMode,
                        "visible" to it.visible,
                    )
                },
            )
            try {
                File(feuilletDir, PENDING_LAYERS_FILE).writeText(SimpleJson.formatObject(payload), Charsets.UTF_8)
            } catch (_: IOException) {
                // Ignorer si l'écriture échoue : le feuillet restera utilisable avec un calque par défaut.
            }
        }

        /** Lit puis supprime les calques en attente d'un feuillet créé depuis un gabarit. */
        fun readAndClearPendingLayers(feuilletDir: File): List<SheetTemplateLayer>? {
            val file = File(feuilletDir, PENDING_LAYERS_FILE)
            if (!file.isFile) return null
            val raw = try {
                file.readText(Charsets.UTF_8)
            } catch (_: IOException) {
                null
            } finally {
                file.delete()
            }
            val map = raw?.let(SimpleJson::parseObjectOrNull) ?: return null
            val items = map["layers"] as? List<*> ?: return null
            return items.mapNotNull { item ->
                val m = item as? Map<*, *> ?: return@mapNotNull null
                val name = m["name"] as? String ?: return@mapNotNull null
                val opacity = (m["opacity"] as? Number)?.toFloat()?.takeIf { it.isFinite() } ?: return@mapNotNull null
                SheetTemplateLayer(
                    name = name,
                    opacity = opacity.coerceIn(0f, 1f),
                    blendMode = (m["blendMode"] as? Number)?.toInt()?.coerceAtLeast(0) ?: 0,
                    visible = m["visible"] as? Boolean ?: true,
                )
            }.takeIf { it.isNotEmpty() }
        }
    }
}
