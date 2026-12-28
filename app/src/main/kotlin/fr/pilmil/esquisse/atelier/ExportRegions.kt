package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.library.LibraryRepository
import java.io.File
import org.json.JSONArray
import org.json.JSONObject

internal data class ExportRegion(val left: Int, val top: Int, val right: Int, val bottom: Int)

internal object ExportRegions {
    private const val FILE_NAME = "export-regions.json"

    fun read(directory: File): LinkedHashMap<String, ExportRegion> {
        val file = File(directory, FILE_NAME)
        if (!file.isFile) return linkedMapOf()
        val entries = JSONArray(file.readText())
        return linkedMapOf<String, ExportRegion>().apply {
            for (index in 0 until entries.length()) {
                val item = entries.getJSONObject(index)
                put(
                    item.getString("name"),
                    ExportRegion(item.getInt("left"), item.getInt("top"), item.getInt("right"), item.getInt("bottom")),
                )
            }
        }
    }

    fun write(directory: File, regions: Map<String, ExportRegion>) {
        val entries = JSONArray()
        regions.forEach { (name, region) ->
            entries.put(
                JSONObject().put("name", name).put("left", region.left).put("top", region.top)
                    .put("right", region.right).put("bottom", region.bottom),
            )
        }
        LibraryRepository.atomicWriteBytes(File(directory, FILE_NAME), entries.toString().encodeToByteArray())
    }
}
