package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.PaperFormat
import kotlin.math.roundToInt

enum class ReadingDirection {
    LEFT_TO_RIGHT,
    RIGHT_TO_LEFT,
}

data class ComicPanelBox(
    val index: Int,
    val leftPx: Float,
    val topPx: Float,
    val rightPx: Float,
    val bottomPx: Float,
)

/**
 * Configuration de planche BD (cases, gouttières, fond perdu et sens de lecture).
 * Calque d'aide non exporté dans le rendu final.
 */
data class ComicBoardConfig(
    val cols: Int = 2,
    val rows: Int = 3,
    val bleedMm: Int = 3,
    val gutterMm: Int = 4,
    val direction: ReadingDirection = ReadingDirection.LEFT_TO_RIGHT,
    val enabled: Boolean = false,
) {
    fun normalized(): ComicBoardConfig = copy(
        cols = cols.coerceIn(1, MAX_COLS),
        rows = rows.coerceIn(1, MAX_ROWS),
        bleedMm = bleedMm.coerceIn(0, MAX_BLEED_MM),
        gutterMm = gutterMm.coerceIn(0, MAX_GUTTER_MM),
    )

    fun bleedPx(dpi: Double): Float = (bleedMm * dpi / MM_PER_INCH).toFloat().coerceAtLeast(0f)

    fun gutterPx(dpi: Double): Float = (gutterMm * dpi / MM_PER_INCH).toFloat().coerceAtLeast(0f)

    /**
     * Calcule les rectangles de cases en pixels de toile, ordonnés selon [direction].
     */
    fun panels(widthPx: Int, heightPx: Int, dpi: Double): List<ComicPanelBox> {
        if (widthPx <= 0 || heightPx <= 0) return emptyList()
        val norm = normalized()
        val bleed = bleedPx(dpi)
        val gutter = gutterPx(dpi)
        val innerW = (widthPx - 2f * bleed).coerceAtLeast(1f)
        val innerH = (heightPx - 2f * bleed).coerceAtLeast(1f)
        val cellW = ((innerW - (norm.cols - 1) * gutter) / norm.cols).coerceAtLeast(1f)
        val cellH = ((innerH - (norm.rows - 1) * gutter) / norm.rows).coerceAtLeast(1f)

        val result = ArrayList<ComicPanelBox>(norm.cols * norm.rows)
        var order = 1
        for (row in 0 until norm.rows) {
            val colRange = if (norm.direction == ReadingDirection.RIGHT_TO_LEFT) {
                (norm.cols - 1) downTo 0
            } else {
                0 until norm.cols
            }
            for (col in colRange) {
                val left = bleed + col * (cellW + gutter)
                val top = bleed + row * (cellH + gutter)
                result.add(
                    ComicPanelBox(
                        index = order++,
                        leftPx = left,
                        topPx = top,
                        rightPx = left + cellW,
                        bottomPx = top + cellH,
                    ),
                )
            }
        }
        return result
    }

    companion object {
        const val MAX_COLS = 4
        const val MAX_ROWS = 6
        const val MAX_BLEED_MM = 10
        const val MAX_GUTTER_MM = 10
        private const val MM_PER_INCH = 25.4
        private const val A4_WIDTH_MM = 210.0
        private const val PT_PER_INCH = 72.0
        private const val A4_SHORT_PT = 595
        private const val A4_LONG_PT = 842

        fun dpiFor(paper: PaperFormat?, widthPx: Int): Double =
            paper?.dpi?.takeIf { it > 0 }?.toDouble()
                ?: if (widthPx > 0) widthPx * MM_PER_INCH / A4_WIDTH_MM else 300.0

        /**
         * Dimensions physiques en points PostScript (1/72 pouce) cohérentes avec `PdfNotebookExporter`.
         */
        fun pdfPagePoints(paper: PaperFormat?, widthPx: Int, heightPx: Int): Pair<Int, Int> {
            val matched = paper?.takeIf { it.pixels() == (widthPx to heightPx) }
            if (matched != null) {
                val wPt = (matched.widthMm * PT_PER_INCH / MM_PER_INCH).roundToInt().coerceAtLeast(1)
                val hPt = (matched.heightMm * PT_PER_INCH / MM_PER_INCH).roundToInt().coerceAtLeast(1)
                return wPt to hPt
            }
            val landscape = widthPx > heightPx
            return if (landscape) A4_LONG_PT to A4_SHORT_PT else A4_SHORT_PT to A4_LONG_PT
        }
    }
}
