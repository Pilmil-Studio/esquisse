package fr.pilmil.esquisse.atelier

import android.content.Context
import android.net.Uri
import fr.pilmil.esquisse.backup.JournalArchiveReader
import fr.pilmil.esquisse.engine.DeviceClass
import fr.pilmil.esquisse.engine.DeviceProfile
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.EsquisseFiles
import fr.pilmil.esquisse.engine.ImportedPaper
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.export.HeadlessPageWriter
import fr.pilmil.esquisse.export.HeadlessSheetBands
import fr.pilmil.esquisse.export.PdfNotebookImporter
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.GridType
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.PdfCarnetImport
import fr.pilmil.esquisse.library.PdfCarnetImporter
import fr.pilmil.esquisse.library.PdfImportMemory
import fr.pilmil.esquisse.library.SheetOrganizer
import fr.pilmil.esquisse.library.VariantNode
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.flowOf
import kotlinx.coroutines.isActive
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
    private val budgetFlow: Flow<MemoryBudgetResult> = flowOf(budget),
) {
    /** Plus grand côté accepté à l'import : l'aire reste sous celle du budget, la taille passe `clampDimensionsToBudget` intacte. */
    private val importMaxSide: Int =
        minOf(maxOf(budget.canvasWidth, budget.canvasHeight), floor(sqrt(budget.canvasWidth.toDouble() * budget.canvasHeight)).toInt())

    /** Capacités de l'Atelier pour ce budget ; point d'appel du panneau Calques pour l'avertissement de calques conseillés. */
    fun capabilities(deviceClass: DeviceClass = DeviceProfile.sessionClass()): AtelierCapabilities =
        AtelierCapabilities.of(deviceClass, budget)

    /** [capabilities] tenu à jour pendant la première session, quand la classe de l'appareil se précise. */
    fun capabilitiesFlow(): Flow<AtelierCapabilities> = AtelierCapabilities.flow(budgetFlow)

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
        val based = repository.markImportedBase(carnetId, sheet.meta.id) ?: sized
        val paper = if (src.extension.equals("ora", ignoreCase = true)) readImportedPaper(sheet.dir, size) else null
        val meta = paper?.let { repository.applyImportedPaper(carnetId, sheet.meta.id, it) } ?: based
        ImportOutcome(sheet.copy(meta = meta), EsquisseConstants.ES_OK, warnings.toString())
    }

    /** Un papier illisible n'empêche pas l'import : le feuillet garde le papier par défaut. */
    private fun readImportedPaper(dir: File, size: Pair<Int, Int>): ImportedPaper? = runCatching {
        val e = EsquisseEngine(HeadlessSheetBands.HEADLESS_BUDGET, size.first, size.second, 1f, headless = true)
        try {
            if (!e.isCreated || e.docOpen(dir.absolutePath) != EsquisseConstants.ES_OK) return@runCatching null
            e.docImportedPaper().also { e.docClose() }
        } finally {
            e.destroy()
        }
    }.getOrNull()

    /**
     * Importe un PDF, une page par feuillet : la page est sur le calque du bas, un calque vide au-dessus reçoit les
     * annotations. Une seule page est en mémoire à la fois.
     *
     * Annuler (par [isCancelled] ou en annulant la coroutine) ou échouer retire les pages déjà écrites. Un document de plus
     * de `PdfImportOptions.DEFAULT_MAX_PAGES` pages s'importe par tranches : rappeler avec [PdfCarnetImport.carnetId] et
     * [PdfCarnetImport.nextPage].
     *
     * @param carnetId carnet à compléter ; null pour en créer un nommé [title].
     * @param onProgress pages écrites et pages de la tranche, sur un thread de travail.
     */
    suspend fun importPdf(
        context: Context,
        uri: Uri,
        title: String,
        carnetId: String? = null,
        firstPage: Int = 0,
        isCancelled: () -> Boolean = { false },
        onProgress: (done: Int, total: Int) -> Unit = { _, _ -> },
    ): PdfCarnetImport = withContext(Dispatchers.IO) {
        val options = PdfImportMemory.options(budget, firstPage)
        PdfCarnetImporter(repository).run(carnetId, title, HeadlessPageWriter()) { sink ->
            PdfNotebookImporter().importFromUri(
                context, uri, sink, options,
                isCancelled = { !isActive || isCancelled() },
                onProgress = { page, count -> onProgress(page + 1, count) },
            )
        }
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

    /** Extrait une archive reçue dans un dossier temporaire ; [onUnpacked] le supprime après usage. */
    suspend fun unpackPeerArchive(input: InputStream, staging: File, width: Int, height: Int): String =
        withContext(Dispatchers.IO) {
            JournalArchiveReader(repository).unpackPeer(input, staging) { w, h -> w == width && h == height }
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

    /** Refusé (false) tant qu'un autre feuillet du carnet dépend de celui-ci. */
    suspend fun discardSheet(sheet: FeuilletEntry): Boolean = withContext(Dispatchers.IO) {
        repository.deleteFeuillet(sheet.carnetId, sheet.meta.id)
    }

    suspend fun dependentSheets(sheet: FeuilletEntry): List<FeuilletEntry> =
        withContext(Dispatchers.IO) { repository.feuilletDependents(sheet.carnetId, sheet.meta.id) }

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

    /**
     * Crée un feuillet initialisé avec un calque vectoriel (`ES_NODE_VECTOR`, `state.bin` v7) prêt à dessiner en SVG.
     */
    suspend fun createVectorFeuillet(
        carnetId: String,
        title: String,
        paperColorArgb: Int,
        gridType: GridType,
        widthPx: Int,
        heightPx: Int,
        physicalPaper: fr.pilmil.esquisse.engine.PaperFormat? = null,
    ): FeuilletEntry? = withContext(Dispatchers.IO) {
        val sheet = repository.createFeuillet(
            carnetId = carnetId,
            title = title,
            paperColorArgb = paperColorArgb,
            gridType = gridType,
            widthPx = widthPx,
            heightPx = heightPx,
            physicalPaper = physicalPaper,
        ) ?: return@withContext null
        val engine = EsquisseEngine(HeadlessSheetBands.HEADLESS_BUDGET, widthPx, heightPx, 1f, headless = true)
        val ok = try {
            if (!engine.isCreated || engine.docOpen(sheet.dir.absolutePath) != EsquisseConstants.ES_OK) {
                false
            } else {
                val firstId = engine.layers().firstOrNull()?.id ?: -1
                val vecId = engine.vectorLayerAdd(0, -1)
                if (vecId > 0) {
                    if (firstId > 0 && firstId != vecId) engine.layerRemove(firstId)
                    engine.layerSetActive(vecId)
                    engine.docCheckpoint() == EsquisseConstants.ES_OK
                } else {
                    false
                }
            }
        } finally {
            runCatching { engine.docClose() }
            engine.destroy()
        }
        if (!ok) {
            repository.deleteFeuillet(carnetId, sheet.meta.id)
            return@withContext null
        }
        sheet
    }
}
