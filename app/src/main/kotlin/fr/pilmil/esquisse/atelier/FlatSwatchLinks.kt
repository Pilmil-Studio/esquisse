package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.SimpleJson
import java.io.File

internal data class FlatSwatch(val paletteId: String, val swatchId: String)

internal data class FlatSwatchLink(
    val layer: Int,
    val label: Int,
    val swatch: FlatSwatch,
    val applied: Int,
    val previous: List<Int> = emptyList(),
) {
    /**
     * Amène l'aplat à [color]. Une annulation peut avoir rendu aux pixels une couleur déjà appliquée : toutes sont
     * recolorées. Les pixels d'une autre couleur (retouchés à la main) restent. [recolor] renvoie un code moteur.
     */
    fun follow(color: Int, recolor: (from: Int, to: Int) -> Int): FlatSwatchLink {
        val stale = (previous + applied).filter { it != color }.distinct()
        if (stale.map { recolor(it, color) }.any { it < 0 } || color == applied) return this
        return copy(applied = color, previous = (previous - color - applied + applied).takeLast(MAX_PREVIOUS))
    }

    private companion object {
        const val MAX_PREVIOUS = 16
    }
}

internal class FlatSwatchLinks(dir: File) {
    private val file = File(dir, "flat-swatches.json")

    fun read(): List<FlatSwatchLink> {
        if (!file.isFile) return emptyList()
        val document = requireNotNull(SimpleJson.parseObjectOrNull(file.readText()))
        return (document["links"] as? List<*>).orEmpty().mapNotNull { item ->
            val entry = item as? Map<*, *> ?: return@mapNotNull null
            val layer = (entry["layer"] as? Number)?.toInt()?.takeIf { it > 0 } ?: return@mapNotNull null
            val label = (entry["label"] as? Number)?.toInt()?.takeIf { it in 1..255 } ?: return@mapNotNull null
            val palette = entry["palette"] as? String ?: return@mapNotNull null
            val swatch = entry["swatch"] as? String ?: return@mapNotNull null
            val color = (entry["applied"] as? Number)?.toInt() ?: return@mapNotNull null
            val previous = (entry["previous"] as? List<*>).orEmpty().mapNotNull { (it as? Number)?.toInt() }
            FlatSwatchLink(layer, label, FlatSwatch(palette, swatch), color, previous)
        }
    }

    fun write(links: List<FlatSwatchLink>) {
        val entries = links.map {
            mapOf(
                "layer" to it.layer,
                "label" to it.label,
                "palette" to it.swatch.paletteId,
                "swatch" to it.swatch.swatchId,
                "applied" to it.applied,
                "previous" to it.previous,
            )
        }
        LibraryRepository.atomicWriteBytes(file, SimpleJson.formatObject(mapOf("links" to entries)).toByteArray())
    }
}
