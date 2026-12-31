package fr.pilmil.esquisse.color

import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow
import kotlin.math.roundToInt
import kotlin.math.sqrt

/**
 * Mélangeur pigmentaire spectral Kubelka-Munk 4 bandes (portage exact de
 * `engine/src/innovations/PigmentPhysics.cpp`) : bleu + jaune donnent un vert saturé au lieu d'un gris RGB.
 */
object SpectralMixer {
    const val MIN_BAND_REFLECTANCE = 0.002f
    const val DEFAULT_STRIP_STEPS = 7

    /** Mélange spectral entre deux couleurs ARGB ([ratio] = 0 -> [argbA], 1 -> [argbB]). */
    fun mixPair(argbA: Int, argbB: Int, ratio: Float): Int {
        val t = ratio.coerceIn(0f, 1f)
        if (t == 0f) return argbA
        if (t == 1f) return argbB
        val aA = ((argbA ushr 24) and 0xFF) / 255f
        val aB = ((argbB ushr 24) and 0xFF) / 255f

        val spA = rgbToSpectrum4(
            srgbToLinear((argbA ushr 16) and 0xFF),
            srgbToLinear((argbA ushr 8) and 0xFF),
            srgbToLinear(argbA and 0xFF),
        )
        val spB = rgbToSpectrum4(
            srgbToLinear((argbB ushr 16) and 0xFF),
            srgbToLinear((argbB ushr 8) and 0xFF),
            srgbToLinear(argbB and 0xFF),
        )

        val out = FloatArray(4)
        for (i in 0 until 4) {
            val ksA = reflectanceToKs(spA[i])
            val ksB = reflectanceToKs(spB[i])
            out[i] = ksToReflectance((1f - t) * ksA + t * ksB)
        }
        return packSpectrum(out, (1f - t) * aA + t * aB)
    }

    /** Mélange pondéré de 1 à N godets ARGB ; renvoie 0xFF000000 si aucun godet valide. */
    fun mixWells(colors: List<Int>, weights: List<Float>): Int {
        if (colors.isEmpty()) return 0xFF000000.toInt()
        val count = min(colors.size, weights.size)
        var totalWeight = 0f
        for (i in 0 until count) {
            val w = weights[i]
            if (w.isFinite() && w > 0f) totalWeight += w
        }
        if (totalWeight <= 1e-6f) return colors.first()

        val ksSum = FloatArray(4)
        var alphaSum = 0f
        for (i in 0 until count) {
            val w = weights[i].takeIf { it.isFinite() && it > 0f } ?: continue
            val normW = w / totalWeight
            val argb = colors[i]
            val sp = rgbToSpectrum4(
                srgbToLinear((argb ushr 16) and 0xFF),
                srgbToLinear((argb ushr 8) and 0xFF),
                srgbToLinear(argb and 0xFF),
            )
            for (b in 0 until 4) ksSum[b] += normW * reflectanceToKs(sp[b])
            alphaSum += normW * (((argb ushr 24) and 0xFF) / 255f)
        }
        val out = FloatArray(4) { i -> ksToReflectance(ksSum[i]) }
        return packSpectrum(out, alphaSum)
    }

    /** Bande de [steps] nuances progressives mélangées en Kubelka-Munk de [argbA] vers [argbB]. */
    fun mixStrip(argbA: Int, argbB: Int, steps: Int = DEFAULT_STRIP_STEPS): List<Int> {
        val safeSteps = steps.coerceAtLeast(2)
        return List(safeSteps) { idx -> mixPair(argbA, argbB, idx.toFloat() / (safeSteps - 1).toFloat()) }
    }

    private fun reflectanceToKs(r: Float): Float {
        val clamped = max(MIN_BAND_REFLECTANCE, r)
        val oneMinus = 1f - clamped
        return (oneMinus * oneMinus) / (2f * clamped)
    }

    private fun ksToReflectance(ks: Float): Float =
        (1f + ks - sqrt(ks * ks + 2f * ks)).coerceIn(0f, 1f)

    private fun srgbToLinear(channel: Int): Float {
        val x = channel.coerceIn(0, 255) / 255f
        return if (x <= 0.04045f) x / 12.92f else ((x + 0.055f) / 1.055f).pow(2.4f)
    }

    private fun linearToSrgb(x: Float): Int {
        val v = x.coerceIn(0f, 1f)
        val s = if (v <= 0.0031308f) v * 12.92f else 1.055f * v.pow(1f / 2.4f) - 0.055f
        return (s.coerceIn(0f, 1f) * 255f).roundToInt()
    }

    private fun rgbToSpectrum4(r: Float, g: Float, b: Float): FloatArray = floatArrayOf(
        max(MIN_BAND_REFLECTANCE, (0.90f * b + 0.10f * g).coerceIn(0f, 1f)),
        max(MIN_BAND_REFLECTANCE, (0.55f * g + 0.35f * b + 0.30f * r).coerceIn(0f, 1f)),
        max(MIN_BAND_REFLECTANCE, (0.55f * g + 0.55f * r + 0.05f * b).coerceIn(0f, 1f)),
        max(MIN_BAND_REFLECTANCE, (0.90f * r + 0.10f * g).coerceIn(0f, 1f)),
    )

    private fun packSpectrum(sp: FloatArray, alpha: Float): Int {
        val b = (sp[0] * 1.02f - sp[2] * 0.05f).coerceIn(0f, 1f)
        val r = (sp[3] * 1.02f - sp[0] * 0.05f).coerceIn(0f, 1f)
        val g = (0.65f * sp[1] + 0.55f * sp[2] - 0.15f * sp[0] - 0.15f * sp[3]).coerceIn(0f, 1f)
        val aOut = (alpha.coerceIn(0f, 1f) * 255f).roundToInt()
        return (aOut shl 24) or (linearToSrgb(r) shl 16) or (linearToSrgb(g) shl 8) or linearToSrgb(b)
    }
}
