package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.backup.JournalArchiveReader
import fr.pilmil.esquisse.engine.DeviceClass
import fr.pilmil.esquisse.engine.DeviceProfile
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseFiles
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.SheetOrganizer
import fr.pilmil.esquisse.library.VariantNode
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import java.io.InputStream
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

    /** Capacités de l'Atelier pour ce budget ; point d'appel du panneau Calques pour l'avertissement de calques conseillés. */
    fun capabilities(deviceClass: DeviceClass = DeviceProfile.sessionClass()): AtelierCapabilities =
        AtelierCapabilities.of(deviceClass, budget)

    suspend fun importDocument(carnetId: String, src: File, title: String): ImportOutcome = withContext(Dispatchers.IO) {
        val sheet = repository.createFeuillet(carnetId, title) ?: return@withContext ImportOutcome(null, EsquisseConstants.ES_ERR_STATE, "")
        val warnings = StringBuilder()
        val rc = EsquisseFiles.importDocument(src.absolutePath, sheet.dir.absolutePath, importMaxSide, warnings)
        val size = if (rc == EsquisseConstants.ES_OK) EsquisseFiles.readDocSize(sheet.dir.absolutePath) else null
        if (size == null || MemoryBudget.clampDimensionsToBudget(size.first, size.second, budget) != size) {
            repository.deleteFeuillet(carnetId, sheet.meta.id)
            return@withContext ImportOutcome(null, if (rc == EsquisseConstants.ES_OK) EsquisseConstants.ES_ERR_UNSUPPORTED else rc, warnings.toString())
        }
        val sized = repository.updateFeuilletSize(carnetId, sheet.meta.id, size.first, size.second) ?: sheet.meta
        val meta = repository.markImportedBase(carnetId, sheet.meta.id) ?: sized
        ImportOutcome(sheet.copy(meta = meta), EsquisseConstants.ES_OK, warnings.toString())
    }

    /**
     * Importe une archive de journal (`.esqj`) en nouveau feuillet du carnet [carnetId] ; le moteur le reconstruit par
     * rejeu à la première ouverture. La toile de l'archive doit passer `clampDimensionsToBudget` intacte (le rejeu
     * suppose les mêmes coordonnées). Lève `JournalArchiveException`.
     */
    suspend fun importJournalArchive(carnetId: String, input: InputStream, titleSuffix: String): FeuilletEntry =
        withContext(Dispatchers.IO) {
            JournalArchiveReader(repository).importInto(carnetId, input, titleSuffix) { w, h ->
                MemoryBudget.clampDimensionsToBudget(w, h, budget) == (w to h)
            }
        }

    suspend fun prepareVariantSheet(
        from: FeuilletEntry,
        title: String,
        width: Int,
        height: Int,
        step: Int,
        branchBase: String,
    ): FeuilletEntry? = withContext(Dispatchers.IO) {
        repository.prepareVariant(from, title, width, height, step, branchBase)
    }

    suspend fun publishVariant(sheet: FeuilletEntry): FeuilletEntry? = withContext(Dispatchers.IO) {
        repository.publishVariant(sheet)
    }

    suspend fun discardVariantDraft(sheet: FeuilletEntry) = withContext(Dispatchers.IO) {
        repository.discardVariantDraft(sheet)
    }

    // ---- Variantes ----

    suspend fun variantTree(sheet: FeuilletEntry): List<VariantNode> =
        withContext(Dispatchers.IO) { SheetOrganizer.variantTree(repository.listFeuillets(sheet.carnetId), sheet.meta.id) }

    suspend fun renameBranch(sheet: FeuilletEntry, name: String) =
        withContext(Dispatchers.IO) { repository.renameBranch(sheet.carnetId, sheet.meta.id, name) }

    suspend fun adoptVariant(sheet: FeuilletEntry, previousBranchName: String): Boolean =
        withContext(Dispatchers.IO) { repository.adoptVariant(sheet.carnetId, sheet.meta.id, previousBranchName) }

    /** Feuillet à rouvrir pour ce carnet : le dernier ouvert ou adopté, sinon l'original si la variante a disparu. */
    suspend fun activeSheet(carnetId: String): FeuilletEntry? =
        withContext(Dispatchers.IO) { repository.activeFeuillet(carnetId) }

    suspend fun setActiveSheet(sheet: FeuilletEntry): Boolean =
        withContext(Dispatchers.IO) { repository.setActiveFeuillet(sheet.carnetId, sheet.meta.id) }

    suspend fun findSheet(carnetId: String, id: String): FeuilletEntry? =
        withContext(Dispatchers.IO) { repository.findFeuillet(carnetId, id) }

    suspend fun discardSheet(sheet: FeuilletEntry) = withContext(Dispatchers.IO) {
        repository.deleteFeuillet(sheet.carnetId, sheet.meta.id)
    }

    suspend fun listSheets(carnetId: String): List<FeuilletEntry> =
        withContext(Dispatchers.IO) { repository.listFeuillets(carnetId) }

    suspend fun saveAnimation(sheet: FeuilletEntry, mode: Boolean, fps: Int, bgLayerId: Int, holds: Map<Int, Int>) =
        withContext(Dispatchers.IO) {
            repository.saveFeuilletAnimation(sheet.dir, mode, fps, bgLayerId, holds)
        }

    suspend fun saveWorkspaceMode(sheet: FeuilletEntry, mode: WorkspaceMode) =
        withContext(Dispatchers.IO) {
            repository.saveFeuilletWorkspaceMode(sheet.dir, mode)
        }
}
