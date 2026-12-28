package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.library.CarnetEntry
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.LibraryRepository
import java.io.File
import org.json.JSONArray
import org.json.JSONObject

internal data class RecipeZone(val name: String, val width: Int, val height: Int) {
    init {
        require(name.isNotBlank() && width > 0 && height > 0)
    }
}

internal data class RecipeOutput(
    val sheet: FeuilletEntry,
    val zone: RecipeZone,
    val region: ExportRegion,
    val filename: String,
)

internal data class MissingRecipeZone(val sheet: FeuilletEntry, val zone: String)
internal data class NotebookExportPlan(val outputs: List<RecipeOutput>, val missing: List<MissingRecipeZone>)

internal data class NotebookExportRecipe(val prefix: String, val zones: List<RecipeZone>) {
    init {
        require(zones.isNotEmpty() && zones.distinctBy { it.name }.size == zones.size)
    }

    fun plan(notebook: CarnetEntry): NotebookExportPlan {
        val outputs = mutableListOf<RecipeOutput>()
        val missing = mutableListOf<MissingRecipeZone>()
        notebook.feuillets.forEachIndexed { index, sheet ->
            val regions = ExportRegions.read(sheet.dir)
            zones.forEachIndexed { zoneIndex, zone ->
                val region = regions[zone.name]
                if (region == null) {
                    missing.add(MissingRecipeZone(sheet, zone.name))
                } else {
                    val filename = "${safeSegment(prefix)}_${index + 1}_${zoneIndex + 1}_${safeSegment(zone.name)}.png"
                    outputs.add(RecipeOutput(sheet, zone, region, filename))
                }
            }
        }
        return NotebookExportPlan(outputs, missing)
    }

    private fun safeSegment(value: String): String =
        value.replace(Regex("[^\\p{L}\\p{N}_-]"), "_").take(40).ifEmpty { "esquisse" }
}

internal object NotebookExportRecipes {
    private const val FILE_NAME = "export-recipes.json"

    fun read(directory: File): Map<String, NotebookExportRecipe> {
        val file = File(directory, FILE_NAME)
        if (!file.isFile) return emptyMap()
        val document = JSONObject(file.readText())
        return document.keys().asSequence().associateWith { name ->
            val recipe = document.getJSONObject(name)
            val zones = recipe.getJSONArray("zones")
            NotebookExportRecipe(
                recipe.getString("prefix"),
                List(zones.length()) { index ->
                    val zone = zones.getJSONObject(index)
                    RecipeZone(zone.getString("name"), zone.getInt("width"), zone.getInt("height"))
                },
            )
        }
    }

    fun write(directory: File, recipes: Map<String, NotebookExportRecipe>) {
        val document = JSONObject()
        for ((name, recipe) in recipes) {
            require(name.isNotBlank())
            val zones = JSONArray()
            recipe.zones.forEach { zone ->
                zones.put(JSONObject().put("name", zone.name).put("width", zone.width).put("height", zone.height))
            }
            document.put(name, JSONObject().put("prefix", recipe.prefix).put("zones", zones))
        }
        LibraryRepository.atomicWriteBytes(File(directory, FILE_NAME), document.toString().encodeToByteArray())
    }
}
