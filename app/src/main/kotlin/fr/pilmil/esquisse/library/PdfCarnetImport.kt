package fr.pilmil.esquisse.library

import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import fr.pilmil.esquisse.export.PdfImportOptions
import fr.pilmil.esquisse.export.PdfImportResult
import fr.pilmil.esquisse.export.PdfPagePlan
import fr.pilmil.esquisse.export.PdfPageSink
import java.io.Closeable
import java.io.File
import java.io.IOException

/** Écrit l'image d'une page dans un document neuf ; [close] libère ce qui sert d'une page à l'autre. */
interface PageDocumentWriter<B : Any> : Closeable {
    /**
     * Renvoie les calques à verrouiller : celui qui porte l'image, à annoter par-dessus sans le modifier.
     * Lève [IOException] si le document ne peut pas être écrit en entier dans [dir].
     */
    fun write(dir: File, image: B, plan: PdfPagePlan): List<Int>

    override fun close() = Unit
}

/**
 * Résultat d'un import de PDF.
 *
 * @property carnetId carnet qui a reçu les pages ; null si rien n'a été gardé dans un carnet neuf.
 * @property pages feuillets créés, dans l'ordre du document.
 */
data class PdfCarnetImport(
    val carnetId: String?,
    val pages: List<FeuilletEntry>,
    val result: PdfImportResult,
) {
    /** Page à redemander (`firstPage`) pour importer la suite d'un document plus long que la limite ; null sinon. */
    val nextPage: Int? get() = (result as? PdfImportResult.Success)?.nextPage
}

/** Un feuillet par page : chaque page n'apparaît dans le carnet qu'une fois son document écrit. */
internal class CarnetPageSink<B : Any>(
    private val repository: LibraryRepository,
    private val carnetId: String,
    private val title: (pageIndex: Int) -> String,
    private val writer: PageDocumentWriter<B>,
) : PdfPageSink<B> {
    private val written = ArrayList<FeuilletEntry>()
    val pages: List<FeuilletEntry> get() = written.toList()

    override fun importPage(pageIndex: Int, image: B, plan: PdfPagePlan) {
        val draft = repository.prepareImportedPage(carnetId, title(pageIndex), plan.canvasWidth, plan.canvasHeight)
            ?: throw IOException("Feuillet impossible à créer")
        var published: FeuilletEntry? = null
        try {
            val locked = writer.write(draft.dir, image, plan)
            published = repository.publishImportedPage(draft.copy(meta = draft.meta.copy(lockedLayers = locked)))
        } finally {
            if (published == null) repository.discardImportedPage(draft)
        }
        written += published ?: throw IOException("Page ${pageIndex + 1} incomplète")
    }

    override fun rollback() {
        written.forEach { page -> runCatching { repository.deleteFeuillet(carnetId, page.meta.id) } }
        written.clear()
    }
}

/** Range les pages d'un PDF dans un carnet neuf ou existant. Sans dépendance Android : la lecture est fournie. */
class PdfCarnetImporter(private val repository: LibraryRepository) {

    /**
     * @param carnetId carnet à compléter ; null pour en créer un nommé [title], retiré s'il finit vide.
     * @param readPages lit le PDF et remet les pages une à une à la destination reçue. Appelé une seule fois.
     */
    fun <B : Any> run(
        carnetId: String?,
        title: String,
        writer: PageDocumentWriter<B>,
        readPages: (PdfPageSink<B>) -> PdfImportResult,
    ): PdfCarnetImport {
        val target = carnetId ?: repository.createCarnet(title).meta.id
        val name = title.trim().ifEmpty { LibraryRepository.DEFAULT_CARNET_TITLE }
        val sink = CarnetPageSink(repository, target, { "$name ${it + 1}" }, writer)
        try {
            val result = writer.use { readPages(sink) }
            val pages = sink.pages
            if (carnetId == null && pages.isNotEmpty()) {
                // Le tri par défaut mettrait la dernière page en tête.
                repository.setSheetOrder(target, pages.map { it.meta.id })
                repository.setActiveFeuillet(target, pages.first().meta.id)
            }
            return PdfCarnetImport(target.takeIf { carnetId != null || pages.isNotEmpty() }, pages, result)
        } finally {
            if (carnetId == null && sink.pages.isEmpty()) repository.deleteCarnet(target)
        }
    }
}

/** Mémoire d'un import, qui s'ajoute à celle de l'appli : une page à la fois, dimensionnée d'après le budget. */
object PdfImportMemory {
    /** Moteur sans écran d'une page : les tuiles vont sur disque au fil de l'eau. */
    const val PAGE_ENGINE_BUDGET_BYTES: Long = MemoryBudget.MIN_ENGINE_BUDGET_BYTES

    /** Par pixel : l'image rendue, sa copie pour le moteur et la version prémultipliée qu'il en tire, 4 octets chacune. */
    const val WORK_BYTES_PER_PIXEL: Long = 12L

    /** Part minimale laissée à l'import quand le budget est au plus bas : une page d'environ 2 Mpx. */
    const val MIN_WORK_BYTES: Long = 32L * MemoryBudget.MIB

    /** Plafonds de page tenant dans la part du moteur, sans dépasser la toile que l'appareil sait ouvrir. */
    fun options(budget: MemoryBudgetResult, firstPage: Int = 0): PdfImportOptions {
        val base = PdfImportOptions.fromBudget(budget)
        val affordable = (maxOf(budget.engineBudgetBytes, MIN_WORK_BYTES) - PAGE_ENGINE_BUDGET_BYTES) / WORK_BYTES_PER_PIXEL
        return base.copy(maxPixels = minOf(base.maxPixels, affordable), firstPage = firstPage)
    }
}
