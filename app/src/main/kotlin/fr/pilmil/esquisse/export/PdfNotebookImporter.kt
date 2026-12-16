package fr.pilmil.esquisse.export

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Color
import android.graphics.Rect
import android.graphics.pdf.PdfRenderer
import android.net.Uri
import android.os.ParcelFileDescriptor
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import java.io.Closeable
import java.io.IOException
import java.util.concurrent.CancellationException
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sqrt

/** Dimensions d'une page PDF en points (1/72 de pouce). */
data class PdfPageSize(val width: Int, val height: Int)

/**
 * Toile d'un feuillet importé et rectangle occupé par la page. La page garde son ratio ; des marges blanches
 * n'apparaissent que pour les formats très allongés, dont le petit côté serait sous le minimum d'une toile.
 */
data class PdfPagePlan(
    val canvasWidth: Int,
    val canvasHeight: Int,
    val contentLeft: Int,
    val contentTop: Int,
    val contentWidth: Int,
    val contentHeight: Int,
)

/**
 * @property firstPage index (à partir de 0) de la première page à importer, pour reprendre un import.
 * @property keepPagesOnFailure conserve les pages déjà écrites après une erreur, au lieu de les retirer.
 */
data class PdfImportOptions(
    val maxSidePx: Int = DEFAULT_MAX_SIDE_PX,
    val maxPixels: Long = DEFAULT_MAX_SIDE_PX.toLong() * DEFAULT_MAX_SIDE_PX,
    val maxPages: Int = DEFAULT_MAX_PAGES,
    val firstPage: Int = 0,
    val keepPagesOnFailure: Boolean = false,
) {
    init {
        require(maxSidePx >= MIN_SIDE_PX) { "Plafond de côté trop petit : $maxSidePx" }
        require(maxPixels >= MIN_SIDE_PX.toLong() * MIN_SIDE_PX) { "Plafond de surface trop petit : $maxPixels" }
        require(maxPages > 0) { "Nombre de pages nul" }
        require(firstPage >= 0) { "Première page négative" }
    }

    companion object {
        /** Plus petit côté d'une toile (voir `MemoryBudget.clampDimensionsToBudget`). */
        const val MIN_SIDE_PX: Int = 256
        const val DEFAULT_MAX_SIDE_PX: Int = 2048
        const val DEFAULT_MAX_PAGES: Int = 100

        /** Plafonds de la toile du budget mémoire : une page importée n'est pas redimensionnée à l'ouverture. */
        fun fromBudget(budget: MemoryBudgetResult): PdfImportOptions {
            val side = max(budget.canvasWidth, budget.canvasHeight).coerceAtLeast(MIN_SIDE_PX)
            val area = (budget.canvasWidth.toLong() * budget.canvasHeight)
                .coerceAtLeast(MIN_SIDE_PX.toLong() * MIN_SIDE_PX)
            return PdfImportOptions(maxSidePx = side, maxPixels = area)
        }
    }
}

/** Tranche de pages retenue pour un import. */
data class PdfImportPlan(
    val firstPage: Int,
    val pageCount: Int,
    val documentPageCount: Int,
) {
    val pageIndices: IntRange get() = firstPage until firstPage + pageCount

    /** Il reste des pages après la tranche. */
    val truncated: Boolean get() = firstPage + pageCount < documentPageCount

    /** Valeur de [PdfImportOptions.firstPage] pour la tranche suivante. */
    val nextPage: Int? get() = if (truncated) firstPage + pageCount else null
}

/** Calculs purs : pagination et mise à l'échelle. */
object PdfImportPlanner {
    /** Absorbe l'erreur d'arrondi qui ferait perdre un pixel au côté calé sur le plafond. */
    private const val ROUNDING_EPSILON = 1e-6

    fun paginate(documentPageCount: Int, firstPage: Int, maxPages: Int): PdfImportPlan {
        val total = documentPageCount.coerceAtLeast(0)
        val count = (total - firstPage).coerceIn(0, maxPages)
        return PdfImportPlan(firstPage, count, total)
    }

    /** Agrandit ou réduit la page pour remplir le plafond de côté et de surface, sans changer son ratio. */
    fun planPage(size: PdfPageSize, maxSidePx: Int, maxPixels: Long): PdfPagePlan {
        require(size.width > 0 && size.height > 0) { "Page sans dimensions : ${size.width} × ${size.height}" }
        val minSide = PdfImportOptions.MIN_SIDE_PX
        // Le plafond de côté laisse la place aux marges d'une bande étroite dans la surface permise.
        val sideLimit = min(maxSidePx.toLong(), maxPixels / minSide).toInt()
        val width = size.width.toDouble()
        val height = size.height.toDouble()
        val scale = min(sideLimit / max(width, height), sqrt(maxPixels / (width * height)))

        val contentWidth = floor(width * scale + ROUNDING_EPSILON).toInt().coerceIn(1, sideLimit)
        val contentHeight = floor(height * scale + ROUNDING_EPSILON).toInt().coerceIn(1, sideLimit)
        val canvasWidth = contentWidth.coerceAtLeast(minSide)
        val canvasHeight = contentHeight.coerceAtLeast(minSide)
        return PdfPagePlan(
            canvasWidth = canvasWidth,
            canvasHeight = canvasHeight,
            contentLeft = (canvasWidth - contentWidth) / 2,
            contentTop = (canvasHeight - contentHeight) / 2,
            contentWidth = contentWidth,
            contentHeight = contentHeight,
        )
    }
}

/** Page ouverte ; une seule à la fois. */
interface PdfPageHandle<B : Any> : Closeable {
    val size: PdfPageSize

    /** Image opaque sur fond blanc, aux dimensions de la toile de [plan]. */
    fun render(plan: PdfPagePlan): B
}

interface PdfPageSource<B : Any> {
    val pageCount: Int

    fun openPage(index: Int): PdfPageHandle<B>

    fun release(image: B)
}

/** Destination des pages rendues (un feuillet par page). */
interface PdfPageSink<B : Any> {
    /** [image] est recyclée au retour : l'écrire ou la copier avant de rendre la main. */
    fun importPage(pageIndex: Int, image: B, plan: PdfPagePlan)

    /** Retire les pages écrites par cet import. Ne doit pas lever. */
    fun rollback()
}

enum class PdfImportError {
    UNREADABLE_DOCUMENT,
    PROTECTED_DOCUMENT,
    NO_PAGE,
    PAGE_FAILED,
    OUT_OF_MEMORY,
}

sealed interface PdfImportResult {
    data class Success(val importedPages: Int, val nextPage: Int?) : PdfImportResult

    /** L'import est annulé et les pages écrites sont retirées. */
    data class Cancelled(val renderedPages: Int) : PdfImportResult

    /**
     * @property pageIndex page en cause, `null` si le document n'a pas pu être ouvert.
     * @property keptPages pages conservées (0 après un retrait).
     */
    data class Failed(
        val error: PdfImportError,
        val pageIndex: Int? = null,
        val keptPages: Int = 0,
        val cause: Throwable? = null,
    ) : PdfImportResult
}

/**
 * Déroulé d'un import, sans dépendance Android : une image vivante à la fois, toujours libérée ; les pages
 * écrites sont retirées après une annulation ou une erreur (sauf [PdfImportOptions.keepPagesOnFailure]).
 */
class PdfImportSession<B : Any>(
    private val source: PdfPageSource<B>,
    private val sink: PdfPageSink<B>,
    private val options: PdfImportOptions,
) {
    fun run(
        isCancelled: () -> Boolean = { false },
        onProgress: (pageIndex: Int, pageCount: Int) -> Unit = { _, _ -> },
    ): PdfImportResult {
        val plan = PdfImportPlanner.paginate(source.pageCount, options.firstPage, options.maxPages)
        if (plan.pageCount == 0) return PdfImportResult.Failed(PdfImportError.NO_PAGE)
        var result: PdfImportResult? = null
        try {
            result = importPages(plan, isCancelled, onProgress)
        } finally {
            // `null` : une exception remonte à l'appelant (annulation de coroutine, progression en échec).
            if (mustRollback(result)) sink.rollback()
        }
        return checkNotNull(result)
    }

    private fun mustRollback(result: PdfImportResult?): Boolean = when (result) {
        is PdfImportResult.Success -> false
        is PdfImportResult.Failed -> !options.keepPagesOnFailure
        is PdfImportResult.Cancelled, null -> true
    }

    private fun importPages(
        plan: PdfImportPlan,
        isCancelled: () -> Boolean,
        onProgress: (Int, Int) -> Unit,
    ): PdfImportResult {
        var imported = 0
        for (pageIndex in plan.pageIndices) {
            try {
                if (!importPage(pageIndex, isCancelled)) return PdfImportResult.Cancelled(imported)
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                return failure(PdfImportError.PAGE_FAILED, pageIndex, imported, e)
            } catch (e: OutOfMemoryError) {
                return failure(PdfImportError.OUT_OF_MEMORY, pageIndex, imported, e)
            }
            onProgress(imported, plan.pageCount)
            imported++
        }
        return PdfImportResult.Success(imported, plan.nextPage)
    }

    /** `false` si l'annulation est demandée avant l'écriture de la page. */
    private fun importPage(pageIndex: Int, isCancelled: () -> Boolean): Boolean {
        if (isCancelled()) return false
        val (plan, image) = source.openPage(pageIndex).use { page ->
            val plan = PdfImportPlanner.planPage(page.size, options.maxSidePx, options.maxPixels)
            plan to page.render(plan)
        }
        try {
            if (isCancelled()) return false
            sink.importPage(pageIndex, image, plan)
        } finally {
            source.release(image)
        }
        return true
    }

    private fun failure(error: PdfImportError, pageIndex: Int, imported: Int, cause: Throwable): PdfImportResult =
        PdfImportResult.Failed(
            error = error,
            pageIndex = pageIndex,
            keptPages = if (options.keepPagesOnFailure) imported else 0,
            cause = cause,
        )
}

/**
 * Import d'un PDF avec le seul [PdfRenderer] d'Android. Appels bloquants : à lancer hors du thread principal.
 * `PdfRenderer` exige un fichier à accès direct ; un flux non repositionnable est signalé illisible.
 *
 * `onProgress(pageIndex, pageCount)` suit chaque page écrite ; les deux valeurs portent sur la tranche importée,
 * `pageIndex` partant de 0.
 */
class PdfNotebookImporter {

    fun importFromUri(
        context: Context,
        uri: Uri,
        sink: PdfPageSink<Bitmap>,
        options: PdfImportOptions = PdfImportOptions(),
        isCancelled: () -> Boolean = { false },
        onProgress: (pageIndex: Int, pageCount: Int) -> Unit = { _, _ -> },
    ): PdfImportResult {
        val descriptor = try {
            context.contentResolver.openFileDescriptor(uri, "r")
        } catch (e: IOException) {
            return PdfImportResult.Failed(PdfImportError.UNREADABLE_DOCUMENT, cause = e)
        } catch (e: SecurityException) {
            return PdfImportResult.Failed(PdfImportError.UNREADABLE_DOCUMENT, cause = e)
        } ?: return PdfImportResult.Failed(PdfImportError.UNREADABLE_DOCUMENT)
        return importFromDescriptor(descriptor, sink, options, isCancelled, onProgress)
    }

    /** Prend possession de [descriptor] et le ferme. */
    fun importFromDescriptor(
        descriptor: ParcelFileDescriptor,
        sink: PdfPageSink<Bitmap>,
        options: PdfImportOptions = PdfImportOptions(),
        isCancelled: () -> Boolean = { false },
        onProgress: (pageIndex: Int, pageCount: Int) -> Unit = { _, _ -> },
    ): PdfImportResult {
        var renderer: PdfRenderer? = null
        try {
            val opened = try {
                PdfRenderer(descriptor)
            } catch (e: SecurityException) {
                return PdfImportResult.Failed(PdfImportError.PROTECTED_DOCUMENT, cause = e)
            } catch (e: IOException) {
                return PdfImportResult.Failed(PdfImportError.UNREADABLE_DOCUMENT, cause = e)
            } catch (e: IllegalArgumentException) {
                return PdfImportResult.Failed(PdfImportError.UNREADABLE_DOCUMENT, cause = e)
            }
            renderer = opened
            return PdfImportSession(RendererPageSource(opened), sink, options).run(isCancelled, onProgress)
        } finally {
            // Une fois ouvert, le moteur de rendu possède le descripteur.
            val current = renderer
            if (current != null) current.close() else descriptor.close()
        }
    }

    private class RendererPageSource(private val renderer: PdfRenderer) : PdfPageSource<Bitmap> {
        override val pageCount: Int get() = renderer.pageCount

        override fun openPage(index: Int): PdfPageHandle<Bitmap> = RendererPage(renderer.openPage(index))

        override fun release(image: Bitmap) = image.recycle()
    }

    private class RendererPage(private val page: PdfRenderer.Page) : PdfPageHandle<Bitmap> {
        override val size: PdfPageSize get() = PdfPageSize(page.width, page.height)

        override fun render(plan: PdfPagePlan): Bitmap {
            val bitmap = Bitmap.createBitmap(plan.canvasWidth, plan.canvasHeight, Bitmap.Config.ARGB_8888)
            var rendered = false
            try {
                bitmap.eraseColor(Color.WHITE)
                val destination = Rect(
                    plan.contentLeft,
                    plan.contentTop,
                    plan.contentLeft + plan.contentWidth,
                    plan.contentTop + plan.contentHeight,
                )
                page.render(bitmap, destination, null, PdfRenderer.Page.RENDER_MODE_FOR_PRINT)
                rendered = true
            } finally {
                if (!rendered) bitmap.recycle()
            }
            return bitmap
        }

        override fun close() = page.close()
    }
}
