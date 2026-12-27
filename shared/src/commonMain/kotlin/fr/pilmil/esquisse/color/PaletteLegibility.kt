package fr.pilmil.esquisse.color

import kotlin.math.max
import kotlin.math.min

data class PaletteBoundary(val first: Int, val second: Int, val contrast: Double)

object PaletteLegibility {
    private const val LABEL_COUNT = 256

    /** Indices 1 à 255 pour les aplats. Les zones transparentes ne sont pas analysées. */
    fun lowContrastBoundaries(
        labels: ByteArray,
        width: Int,
        palette: IntArray,
        threshold: Double,
    ): List<PaletteBoundary> {
        require(width > 0 && labels.size % width == 0)
        require(palette.size in 1..LABEL_COUNT && threshold.isFinite() && threshold >= 1.0)
        val luminance = DoubleArray(palette.size) { relativeLuminance(palette[it]) }
        val opaque = BooleanArray(palette.size) { palette[it] ushr 24 == 255 }
        val seen = BooleanArray(palette.size * palette.size)
        val warnings = mutableListOf<PaletteBoundary>()

        fun inspect(first: Int, second: Int) {
            if (first !in 1 until palette.size || second !in 1 until palette.size || first == second ||
                !opaque[first] || !opaque[second]
            ) return
            val low = min(first, second)
            val high = max(first, second)
            val pair = low * palette.size + high
            if (seen[pair]) return
            seen[pair] = true
            val contrast = (max(luminance[low], luminance[high]) + 0.05) /
                (min(luminance[low], luminance[high]) + 0.05)
            if (contrast < threshold) warnings.add(PaletteBoundary(low, high, contrast))
        }

        for (index in labels.indices) {
            val current = labels[index].toInt() and 0xFF
            if (index % width != width - 1) inspect(current, labels[index + 1].toInt() and 0xFF)
            if (index < labels.size - width) inspect(current, labels[index + width].toInt() and 0xFF)
        }
        return warnings.sortedBy { it.contrast }
    }

    private fun relativeLuminance(argb: Int): Double =
        0.2126 * linearSrgb((argb ushr 16) and 255) +
            0.7152 * linearSrgb((argb ushr 8) and 255) +
            0.0722 * linearSrgb(argb and 255)
}
