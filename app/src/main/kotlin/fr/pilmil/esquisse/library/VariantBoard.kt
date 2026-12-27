package fr.pilmil.esquisse.library

import java.io.File
import org.json.JSONArray
import org.json.JSONObject

internal data class VariantBoardItem(val id: String, val note: String = "")

internal class VariantBoard(root: FeuilletEntry) {
    private val file = File(root.dir, "variant-board.json")

    fun read(): List<VariantBoardItem> {
        if (!file.isFile) return emptyList()
        val entries = JSONArray(file.readText())
        return (0 until entries.length()).map { index ->
            val entry = entries.getJSONObject(index)
            VariantBoardItem(entry.getString("id"), entry.getString("note"))
        }
    }

    fun save(items: List<VariantBoardItem>) {
        val entries = JSONArray()
        items.forEach { entries.put(JSONObject().put("id", it.id).put("note", it.note)) }
        LibraryRepository.atomicWriteBytes(file, entries.toString().toByteArray(Charsets.UTF_8))
    }
}
