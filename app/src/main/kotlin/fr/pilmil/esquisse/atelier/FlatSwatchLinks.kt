package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.SimpleJson
import java.io.File

internal data class FlatSwatch(val paletteId: String, val swatchId: String)

internal data class FlatSwatchLink(val layer: Int, val label: Int, val swatch: FlatSwatch, val applied: Int)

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
            FlatSwatchLink(layer, label, FlatSwatch(palette, swatch), color)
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
            )
        }
        LibraryRepository.atomicWriteBytes(file, SimpleJson.formatObject(mapOf("links" to entries)).toByteArray())
    }
}
