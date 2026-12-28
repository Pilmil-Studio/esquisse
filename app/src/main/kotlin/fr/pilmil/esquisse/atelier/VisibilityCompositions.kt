package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.library.LibraryRepository
import java.io.File
import org.json.JSONObject

internal object VisibilityCompositions {
    private const val FILE_NAME = "visibility-compositions.json"

    fun read(directory: File): LinkedHashMap<String, Map<Int, Boolean>> {
        val file = File(directory, FILE_NAME)
        if (!file.isFile) return linkedMapOf()
        val contents = JSONObject(file.readText())
        return contents.keys().asSequence().associateWithTo(linkedMapOf()) { name ->
            val states = contents.getJSONObject(name)
            states.keys().asSequence().associate { id -> id.toInt() to states.getBoolean(id) }
        }
    }

    fun write(directory: File, compositions: Map<String, Map<Int, Boolean>>) {
        val contents = JSONObject()
        compositions.forEach { (name, composition) ->
            val states = JSONObject()
            composition.forEach { (id, visible) -> states.put(id.toString(), visible) }
            contents.put(name, states)
        }
        LibraryRepository.atomicWriteBytes(File(directory, FILE_NAME), contents.toString().encodeToByteArray())
    }
}
