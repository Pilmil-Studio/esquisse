package fr.pilmil.esquisse.color

import fr.pilmil.esquisse.library.SimpleJson
import java.io.File
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.UUID

data class UserPalette(
    val id: String,
    val name: String,
    val colors: List<Int>,
    val swatchIds: List<String> = colors.indices.map { "s_$it" },
)

/** Réglages d'une palette (retour d'essai : « gestion de palette avec paramètres »). */
enum class PaletteArrange { BY_HUE, BY_LIGHTNESS, REMOVE_DUPLICATES, REVERSE }

object PaletteArranger {
    /** Range les couleurs ; les gris (peu saturés) passent après les couleurs dans le tri par teinte. */
    fun arrange(colors: List<Int>, mode: PaletteArrange): List<Int> = when (mode) {
        PaletteArrange.BY_HUE -> colors.sortedWith(
            compareBy<Int> { if (ColorMath.argbToHsl(it).s < GREY_SATURATION) 1 else 0 }
                .thenBy { ColorMath.argbToHsl(it).h }
                .thenBy { ColorMath.argbToHsl(it).l },
        )
        PaletteArrange.BY_LIGHTNESS -> colors.sortedBy { ColorMath.argbToHsl(it).l }
        PaletteArrange.REMOVE_DUPLICATES -> colors.distinctBy { it or 0xFF000000.toInt() }
        PaletteArrange.REVERSE -> colors.asReversed()
    }

    private const val GREY_SATURATION = 0.08f
}

class UserPalettesStore(
    private val file: File,
) {
    fun load(): List<UserPalette> {
        if (!file.isFile) return emptyList()
        val text = runCatching { file.readText(Charsets.UTF_8) }.getOrNull() ?: return emptyList()
        val map = runCatching { SimpleJson.parseObjectOrNull(text) }.getOrNull()
        if (map == null) {
            handleCorrupted()
            return emptyList()
        }
        val version = (map["version"] as? Number)?.toInt()
        if (version != 1) {
            handleCorrupted()
            return emptyList()
        }
        val rawPalettes = map["palettes"] as? List<*> ?: run {
            handleCorrupted()
            return emptyList()
        }
        val result = mutableListOf<UserPalette>()
        for (item in rawPalettes) {
            val pMap = item as? Map<*, *> ?: continue
            val id = (pMap["id"] as? String)?.takeIf { it.isNotBlank() } ?: continue
            val name = (pMap["name"] as? String) ?: id
            val rawColors = pMap["colors"] as? List<Any?> ?: emptyList<Any?>()
            val colors = mutableListOf<Int>()
            for (c in rawColors) {
                if (c is Number) {
                    colors.add(c.toLong().toInt())
                }
            }
            val storedColors = colors.take(30)
            val storedIds = (pMap["swatchIds"] as? List<*>)?.filterIsInstance<String>()
            val swatchIds = storedIds?.takeIf { ids ->
                ids.size == storedColors.size && ids.distinct().size == ids.size && ids.all { it.isNotBlank() }
            } ?: storedColors.indices.map { "s_$it" }
            result.add(UserPalette(id, name, storedColors, swatchIds))
        }
        return result
    }

    internal fun readForBackup(): List<UserPalette> =
        if (file.exists()) decodeBackup(file.readText()) else emptyList()

    internal fun mergeBackup(incoming: List<UserPalette>) {
        if (incoming.isEmpty()) return
        val local = readForBackup()
        val byId = local.associateByTo(linkedMapOf()) { it.id }
        for (palette in incoming) {
            var id = palette.id
            var suffix = 0
            while (id in byId && byId[id] != palette.copy(id = id)) {
                id = "${palette.id}_${++suffix}"
            }
            byId[id] = palette.copy(id = id)
        }
        if (byId.size > local.size) save(byId.values.toList())
    }

    fun save(list: List<UserPalette>) {
        val sanitized = list.map { p ->
            linkedMapOf<String, Any?>(
                "id" to p.id,
                "name" to p.name,
                "colors" to p.colors.take(30).map { it.toLong() },
                "swatchIds" to p.swatchIds.take(30)
            )
        }
        val root = linkedMapOf<String, Any?>(
            "version" to 1,
            "palettes" to sanitized
        )
        val json = SimpleJson.formatObject(root)
        atomicWriteText(file, json)
    }

    fun create(name: String): List<UserPalette> = createWithColors(name, emptyList())

    fun createWithColors(name: String, colors: List<Int>): List<UserPalette> {
        val current = load().toMutableList()
        val trimmed = name.trim().ifEmpty { "Palette" }
        val id = "p_" + System.currentTimeMillis().toString(36) + "_" + (0..999).random()
        val uniqueColors = colors.distinct().take(30)
        current.add(UserPalette(id = id, name = trimmed, colors = uniqueColors))
        save(current)
        return current
    }

    fun restore(palette: UserPalette, index: Int): List<UserPalette> {
        val current = load().toMutableList()
        if (current.any { it.id == palette.id }) {
            return current
        }
        val boundedIndex = index.coerceIn(0, current.size)
        current.add(boundedIndex, palette.withColorOrder(palette.colors.distinct().take(30)))
        save(current)
        return current
    }

    fun rename(id: String, name: String): List<UserPalette> {
        val current = load()
        val trimmed = name.trim()
        val updated = current.map { p ->
            if (p.id == id) p.copy(name = trimmed.ifEmpty { p.name }) else p
        }
        save(updated)
        return updated
    }

    fun delete(id: String): List<UserPalette> {
        val current = load()
        val updated = current.filter { it.id != id }
        save(updated)
        return updated
    }

    fun addColor(id: String, argb: Int): List<UserPalette> {
        val current = load()
        val updated = current.map { p ->
            if (p.id == id) {
                if (p.colors.size >= 30 || p.colors.contains(argb)) {
                    p
                } else {
                    p.copy(colors = p.colors + argb, swatchIds = p.swatchIds + UUID.randomUUID().toString())
                }
            } else {
                p
            }
        }
        save(updated)
        return updated
    }

    fun removeColor(id: String, index: Int): List<UserPalette> {
        val current = load()
        val updated = current.map { p ->
            if (p.id == id) {
                if (index in p.colors.indices) {
                    val mutable = p.colors.toMutableList()
                    mutable.removeAt(index)
                    p.copy(colors = mutable, swatchIds = p.swatchIds.toMutableList().apply { removeAt(index) })
                } else {
                    p
                }
            } else {
                p
            }
        }
        save(updated)
        return updated
    }

    fun replaceColor(id: String, swatchId: String, argb: Int): List<UserPalette> {
        val updated = load().map { palette ->
            val index = palette.swatchIds.indexOf(swatchId)
            if (palette.id != id || index < 0 || argb in palette.colors) return@map palette
            palette.copy(colors = palette.colors.toMutableList().apply { set(index, argb) })
        }
        save(updated)
        return updated
    }

    private fun UserPalette.withColorOrder(order: List<Int>): UserPalette {
        val ids = colors.zip(swatchIds).groupBy({ it.first }, { it.second })
            .mapValues { (_, values) -> ArrayDeque(values) }
        return copy(colors = order, swatchIds = order.map { ids.getValue(it).removeFirst() })
    }

    fun arrange(id: String, mode: PaletteArrange): List<UserPalette> {
        val updated = load().map { palette ->
            when {
                palette.id != id -> palette
                mode == PaletteArrange.REVERSE -> palette.copy(
                    colors = palette.colors.asReversed(),
                    swatchIds = palette.swatchIds.asReversed(),
                )
                else -> palette.withColorOrder(PaletteArranger.arrange(palette.colors, mode))
            }
        }
        save(updated)
        return updated
    }

    fun duplicate(id: String, copySuffix: String): List<UserPalette> {
        val current = load()
        val src = current.firstOrNull { it.id == id } ?: return current
        val copy = src.copy(id = "${src.id}_${System.currentTimeMillis().toString(36)}", name = "${src.name} ($copySuffix)")
        val updated = current + copy
        save(updated)
        return updated
    }

    fun moveColor(id: String, de: Int, vers: Int): List<UserPalette> {
        val current = load()
        val updated = current.map { p ->
            if (p.id == id) {
                if (de in p.colors.indices && vers in p.colors.indices && de != vers) {
                    val mutable = p.colors.toMutableList()
                    val item = mutable.removeAt(de)
                    mutable.add(vers, item)
                    val ids = p.swatchIds.toMutableList().apply { add(vers, removeAt(de)) }
                    p.copy(colors = mutable, swatchIds = ids)
                } else {
                    p
                }
            } else {
                p
            }
        }
        save(updated)
        return updated
    }

    private fun handleCorrupted() {
        if (!file.isFile) return
        val abime = File(file.parentFile, file.name + ".abime")
        if (abime.exists()) {
            abime.delete()
        }
        try {
            Files.move(file.toPath(), abime.toPath(), StandardCopyOption.REPLACE_EXISTING)
        } catch (_: Exception) {
            file.renameTo(abime)
        }
    }

    companion object {
        internal fun decodeBackup(text: String): List<UserPalette> {
            val root = requireNotNull(SimpleJson.parseObjectOrNull(text))
            require(root["version"] == 1L)
            val ids = mutableSetOf<String>()
            return requireNotNull(root["palettes"] as? List<*>).map { item ->
                val data = requireNotNull(item as? Map<*, *>)
                val id = requireNotNull(data["id"] as? String)
                require(id.isNotBlank() && ids.add(id))
                val raw = requireNotNull(data["colors"] as? List<*>)
                require(raw.size <= 30)
                val colors = raw.map {
                    require(it is Long && it in Int.MIN_VALUE..Int.MAX_VALUE)
                    it.toInt()
                }
                val palette = UserPalette(id, requireNotNull(data["name"] as? String), colors)
                if ("swatchIds" !in data) return@map palette
                val keys = requireNotNull(data["swatchIds"] as? List<*>)
                require(keys.size == colors.size && keys.distinct().size == keys.size)
                palette.copy(swatchIds = keys.map { require(it is String && it.isNotBlank()); it })
            }
        }


        fun atomicWriteText(target: File, text: String) {
            target.parentFile?.mkdirs()
            val tmp = File(target.parentFile, ".${target.name}.tmp")
            tmp.writeText(text, Charsets.UTF_8)
            try {
                Files.move(
                    tmp.toPath(),
                    target.toPath(),
                    StandardCopyOption.REPLACE_EXISTING,
                    StandardCopyOption.ATOMIC_MOVE,
                )
            } catch (_: Exception) {
                try {
                    Files.move(tmp.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING)
                } finally {
                    tmp.delete()
                }
            }
        }
    }
}
