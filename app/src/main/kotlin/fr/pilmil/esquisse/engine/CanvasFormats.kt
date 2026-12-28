package fr.pilmil.esquisse.engine

import kotlin.math.max
import kotlin.math.roundToInt

/** Dimensions physiques d'un feuillet, en millimètres et points par pouce. */
data class PaperFormat(val widthMm: Double, val heightMm: Double, val dpi: Int) {
    fun pixels(): Pair<Int, Int>? {
        if (!widthMm.isFinite() || !heightMm.isFinite() || widthMm <= 0 || heightMm <= 0 || dpi <= 0) return null
        if (widthMm * 72.0 / 25.4 !in 1.0..14400.0 || heightMm * 72.0 / 25.4 !in 1.0..14400.0) return null
        val w = widthMm * dpi / 25.4
        val h = heightMm * dpi / 25.4
        if (w < 1 || h < 1 || w > Int.MAX_VALUE || h > Int.MAX_VALUE) return null
        return w.roundToInt() to h.roundToInt()
    }

    fun resized(width: Int, height: Int): PaperFormat = copy(
        widthMm = width * 25.4 / dpi,
        heightMm = height * 25.4 / dpi,
    )

    fun points(): Pair<Int, Int> = (widthMm * 72.0 / 25.4).roundToInt() to (heightMm * 72.0 / 25.4).roundToInt()

    fun landscape(): PaperFormat = copy(widthMm = heightMm, heightMm = widthMm)
}

object CanvasFormats {
    val paperSizes = listOf(148 to 210, 210 to 297, 297 to 420, 420 to 594)

    fun fits(width: Int, height: Int, budget: MemoryBudgetResult): Boolean {
        val maxSide = minOf(4096, max(budget.canvasWidth, budget.canvasHeight))
        val maxArea = budget.canvasWidth.toLong() * budget.canvasHeight
        return width >= 256 && height >= 256 && width <= maxSide && height <= maxSide &&
            width.toLong() * height <= maxArea
    }

    fun lowerCompatibleDpi(paper: PaperFormat, budget: MemoryBudgetResult): Int? {
        // La saisie de la résolution est limitée à quatre chiffres.
        for (dpi in minOf(paper.dpi, 9999) - 1 downTo 1) {
            val (width, height) = paper.copy(dpi = dpi).pixels() ?: continue
            if (fits(width, height, budget)) return dpi
        }
        return null
    }

    fun screenRatio(shortSide: Int, tablet: Boolean, landscape: Boolean, budget: MemoryBudgetResult): Pair<Int, Int> {
        val ratio = if (tablet) 4.0 / 3.0 else 19.5 / 9.0
        var short = minOf(shortSide, 4096)
        while (short > 256 && !fits(short, (short * ratio).roundToInt(), budget)) short--
        val long = (short * ratio).roundToInt()
        return if (landscape) long to short else short to long
    }
}
