package fr.pilmil.esquisse.color

/**
 * Échantillon d'un composite réduit. Les 31 familles opaques les plus fréquentes
 * restent modifiables dans l'aperçu. Les couleurs rares conservent leurs pixels.
 */
class LegibilitySample private constructor(
    private val source: IntArray,
    private val labels: ByteArray,
    val width: Int,
    private val originalPalette: IntArray,
) {
    val height: Int get() = source.size / width
    val palette: IntArray get() = originalPalette.copyOf()

    fun warnings(palette: IntArray, vision: ColorVision?, threshold: Double): List<PaletteBoundary> {
        require(palette.size == originalPalette.size)
        val simulated = if (vision == null) palette else IntArray(palette.size) { vision.simulate(palette[it]) }
        return PaletteLegibility.lowContrastBoundaries(labels, width, simulated, threshold)
    }

    fun render(palette: IntArray, vision: ColorVision?): IntArray {
        require(palette.size == originalPalette.size)
        val adjusted = if (vision == null) palette else IntArray(palette.size) { vision.simulate(palette[it]) }
        return IntArray(source.size) { index ->
            val label = labels[index].toInt()
            val color = source[index]
            if (label != 0 && palette[label] != originalPalette[label]) adjusted[label]
            else vision?.simulate(color) ?: color
        }
    }

    companion object {
        const val MAX_SIDE = 192
        private const val BUCKET_COUNT = 4096
        private const val MAX_COLORS = 31

        fun fromArgb(pixels: IntArray, width: Int): LegibilitySample {
            require(width in 1..MAX_SIDE && pixels.size % width == 0 && pixels.size / width in 1..MAX_SIDE)
            val counts = IntArray(BUCKET_COUNT)
            val representative = IntArray(BUCKET_COUNT)
            for (color in pixels) {
                if (color ushr 24 != 255) continue
                val bucket = bucketOf(color)
                if (counts[bucket]++ == 0) representative[bucket] = color
            }
            val buckets = counts.indices.filter { counts[it] >= 2 }.sortedByDescending { counts[it] }.take(MAX_COLORS)
            val indexByBucket = ByteArray(BUCKET_COUNT)
            val colors = IntArray(buckets.size + 1)
            buckets.forEachIndexed { index, bucket ->
                val label = index + 1
                colors[label] = representative[bucket]
                indexByBucket[bucket] = label.toByte()
            }
            val labels = ByteArray(pixels.size) { index ->
                val color = pixels[index]
                if (color ushr 24 == 255) indexByBucket[bucketOf(color)] else 0
            }
            return LegibilitySample(pixels.copyOf(), labels, width, colors)
        }

        private fun bucketOf(color: Int): Int =
            ((color ushr 12) and 0xF00) or ((color ushr 8) and 0xF0) or ((color ushr 4) and 0xF)
    }
}
