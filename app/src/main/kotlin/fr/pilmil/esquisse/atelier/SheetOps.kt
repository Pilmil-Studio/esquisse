package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseFiles
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.LibraryRepository
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import kotlin.math.floor
import kotlin.math.sqrt

/** Résultat d'une importation ORA / PSD en nouveau feuillet. */
data class ImportOutcome(val sheet: FeuilletEntry?, val rc: Int, val warnings: String)

/** Opérations sur les feuillets qui passent par le dépôt et par le moteur (hors thread de rendu). */
class SheetOps(
    private val repository: LibraryRepository,
    private val budget: MemoryBudgetResult,
) {
    /** Plus grand côté accepté à l'import : l'aire reste sous celle du budget, la taille passe `clampDimensionsToBudget` intacte. */
    private val importMaxSide: Int =
        minOf(maxOf(budget.canvasWidth, budget.canvasHeight), floor(sqrt(budget.canvasWidth.toDouble() * budget.canvasHeight)).toInt())

    suspend fun importDocument(carnetId: String, src: File, title: String): ImportOutcome = withContext(Dispatchers.IO) {
        val sheet = repository.createFeuillet(carnetId, title) ?: return@withContext ImportOutcome(null, EsquisseConstants.ES_ERR_STATE, "")
        val warnings = StringBuilder()
        val rc = EsquisseFiles.importDocument(src.absolutePath, sheet.dir.absolutePath, importMaxSide, warnings)
        val size = if (rc == EsquisseConstants.ES_OK) EsquisseFiles.readDocSize(sheet.dir.absolutePath) else null
        if (size == null || MemoryBudget.clampDimensionsToBudget(size.first, size.second, budget) != size) {
            repository.deleteFeuillet(carnetId, sheet.meta.id)
            return@withContext ImportOutcome(null, if (rc == EsquisseConstants.ES_OK) EsquisseConstants.ES_ERR_UNSUPPORTED else rc, warnings.toString())
        }
        val meta = repository.updateFeuilletSize(carnetId, sheet.meta.id, size.first, size.second) ?: sheet.meta
        ImportOutcome(sheet.copy(meta = meta), EsquisseConstants.ES_OK, warnings.toString())
    }

    /** Crée le feuillet vide qui recevra la variante (même carnet, même papier, même taille). */
    suspend fun createVariantSheet(from: FeuilletEntry, title: String, width: Int, height: Int): FeuilletEntry? =
        withContext(Dispatchers.IO) {
            repository.createFeuillet(
                carnetId = from.carnetId,
                title = title,
                paperColorArgb = from.meta.paperColorArgb,
                gridType = from.meta.gridType,
                widthPx = width,
                heightPx = height,
            )
        }

    suspend fun discardSheet(sheet: FeuilletEntry) = withContext(Dispatchers.IO) {
        repository.deleteFeuillet(sheet.carnetId, sheet.meta.id)
    }

    suspend fun listSheets(carnetId: String): List<FeuilletEntry> =
        withContext(Dispatchers.IO) { repository.listFeuillets(carnetId) }
}
