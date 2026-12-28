package fr.pilmil.esquisse.export

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Paint
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.pdf.PdfDocument
import android.net.Uri
import java.io.IOException
import java.io.OutputStream
import java.nio.ByteBuffer
import java.util.concurrent.CancellationException
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Source de pixels RGBA8 lue par bandes horizontales pour l'export hors-ligne.
 */
interface BandSource {
    val width: Int
    val height: Int

    /**
     * Remplit [out] avec les pixels RGBA8 de la bande `[y0, y0 + h)` à l'échelle [scale].
     * La largeur attendue de la bande est `round(width * scale).coerceAtLeast(1)`.
     */
    fun readBand(scale: Float, y0: Int, h: Int, out: ByteArray)
}

data class PdfSheetInput(
    val title: String,
    val source: BandSource,
    val physicalPaper: fr.pilmil.esquisse.engine.PaperFormat? = null,
)

data class PdfExportProgress(
    val currentPage: Int,
    val totalPages: Int,
)

/**
 * Exporteur PDF multi-pages hors-ligne pour un carnet complet,
 * avec rendu par bandes borné en mémoire (un seul [Bitmap] d'au plus 256 lignes).
 */
class PdfNotebookExporter {

    /**
     * Exporte [sheets] vers l'[uri] choisi par l'utilisateur via SAF.
     */
    fun exportToUri(
        context: Context,
        uri: Uri,
        carnetTitle: String,
        sheets: List<PdfSheetInput>,
        isCancelled: () -> Boolean = { false },
        onProgress: (PdfExportProgress) -> Unit = {},
    ) {
        val out = context.contentResolver.openOutputStream(uri)
            ?: throw IOException("Flux de sortie PDF indisponible pour $uri")
        out.use { stream ->
            exportToStream(
                outputStream = stream,
                carnetTitle = carnetTitle,
                sheets = sheets,
                isCancelled = isCancelled,
                onProgress = onProgress,
            )
        }
    }

    /**
     * Exporte [sheets] en flux dans [outputStream], une page A4 par feuillet.
     */
    fun exportToStream(
        outputStream: OutputStream,
        carnetTitle: String,
        sheets: List<PdfSheetInput>,
        isCancelled: () -> Boolean = { false },
        onProgress: (PdfExportProgress) -> Unit = {},
    ) {
        require(sheets.isNotEmpty()) { "Le carnet ne contient aucun feuillet à exporter" }

        val document = PdfDocument()
        val bitmapPaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
        val footerPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = FOOTER_TEXT_COLOR
            textSize = FOOTER_TEXT_SIZE_PT
        }
        val srcRect = Rect()
        val dstRect = RectF()

        try {
            sheets.forEachIndexed { pageIndex, sheet ->
                if (isCancelled()) {
                    throw CancellationException("Export PDF annulé")
                }

                val src = sheet.source
                require(src.width > 0 && src.height > 0) {
                    "Dimensions invalides pour le feuillet ${sheet.title}"
                }

                val landscape = src.width > src.height
                val physical = sheet.physicalPaper?.takeIf { it.pixels() == (src.width to src.height) }
                val points = physical?.points()
                val pageWidthPt = points?.first ?: if (landscape) A4_LONG_PT else A4_SHORT_PT
                val pageHeightPt = points?.second ?: if (landscape) A4_SHORT_PT else A4_LONG_PT

                val pageInfo = PdfDocument.PageInfo.Builder(
                    pageWidthPt,
                    pageHeightPt,
                    pageIndex + 1,
                ).create()
                val page = document.startPage(pageInfo)

                try {
                    val hasFooter = physical == null && pageIndex == 0 && carnetTitle.isNotBlank()
                    val footerReservePt = if (hasFooter) FOOTER_RESERVE_PT else 0f
                    val availW = pageWidthPt - 2f * PAGE_MARGIN_PT
                    val availH = pageHeightPt - 2f * PAGE_MARGIN_PT - footerReservePt

                    val fitRatio = min(
                        availW / src.width.toFloat(),
                        availH / src.height.toFloat(),
                    )
                    val destW = if (physical != null) pageWidthPt.toFloat() else src.width * fitRatio
                    val destH = if (physical != null) pageHeightPt.toFloat() else src.height * fitRatio
                    val destLeft = if (physical != null) 0f else PAGE_MARGIN_PT + (availW - destW) / 2f
                    val destTop = if (physical != null) 0f else PAGE_MARGIN_PT + (availH - destH) / 2f

                    drawSheetByBands(
                        canvas = page.canvas,
                        source = src,
                        destLeft = destLeft,
                        destTop = destTop,
                        destW = destW,
                        destH = destH,
                        srcRect = srcRect,
                        dstRect = dstRect,
                        paint = bitmapPaint,
                        isCancelled = isCancelled,
                        fullResolution = physical != null,
                    )

                    if (hasFooter) {
                        val footerY = pageHeightPt - FOOTER_BOTTOM_OFFSET_PT
                        page.canvas.drawText(
                            carnetTitle.trim(),
                            PAGE_MARGIN_PT,
                            footerY,
                            footerPaint,
                        )
                    }
                } finally {
                    document.finishPage(page)
                }

                onProgress(PdfExportProgress(currentPage = pageIndex + 1, totalPages = sheets.size))
            }

            if (isCancelled()) {
                throw CancellationException("Export PDF annulé")
            }
            document.writeTo(outputStream)
            outputStream.flush()
        } finally {
            document.close()
        }
    }

    private fun drawSheetByBands(
        canvas: android.graphics.Canvas,
        source: BandSource,
        destLeft: Float,
        destTop: Float,
        destW: Float,
        destH: Float,
        srcRect: Rect,
        dstRect: RectF,
        paint: Paint,
        isCancelled: () -> Boolean,
        fullResolution: Boolean,
    ) {
        val longestSide = max(source.width, source.height).toFloat()
        val renderScale = if (fullResolution) 1f else min(1f, TARGET_RENDER_LONG_PX.toFloat() / longestSide)
        val scaledW = (source.width * renderScale).roundToInt().coerceAtLeast(1)
        val scaledH = (source.height * renderScale).roundToInt().coerceAtLeast(1)

        val maxBandRows = min(MAX_BAND_ROWS, scaledH)
        val bandBitmap = Bitmap.createBitmap(scaledW, maxBandRows, Bitmap.Config.ARGB_8888)
        val bandBytes = ByteArray(scaledW * maxBandRows * 4)
        val bandBuffer = ByteBuffer.wrap(bandBytes)

        try {
            var y0 = 0
            while (y0 < scaledH) {
                if (isCancelled()) {
                    throw CancellationException("Export PDF annulé")
                }
                val bandRows = min(maxBandRows, scaledH - y0)
                source.readBand(renderScale, y0, bandRows, bandBytes)

                bandBuffer.rewind()
                bandBitmap.copyPixelsFromBuffer(bandBuffer)

                val topPt = destTop + (y0.toFloat() / scaledH.toFloat()) * destH
                val bottomPt = destTop + ((y0 + bandRows).toFloat() / scaledH.toFloat()) * destH
                srcRect.set(0, 0, scaledW, bandRows)
                dstRect.set(destLeft, topPt, destLeft + destW, bottomPt)
                canvas.drawBitmap(bandBitmap, srcRect, dstRect, paint)

                y0 += bandRows
            }
        } finally {
            bandBitmap.recycle()
        }
    }

    companion object {
        const val A4_SHORT_PT: Int = 595
        const val A4_LONG_PT: Int = 842
        const val PAGE_MARGIN_PT: Float = 28f
        const val MAX_BAND_ROWS: Int = 256
        private const val TARGET_RENDER_LONG_PX: Int = 1684
        private const val FOOTER_RESERVE_PT: Float = 18f
        private const val FOOTER_BOTTOM_OFFSET_PT: Float = 12f
        private const val FOOTER_TEXT_SIZE_PT: Float = 9f
        private const val FOOTER_TEXT_COLOR: Int = 0xFF5C5A55.toInt()
    }
}
