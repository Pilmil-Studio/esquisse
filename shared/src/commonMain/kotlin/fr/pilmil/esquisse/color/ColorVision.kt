package fr.pilmil.esquisse.color

import kotlin.math.pow
import kotlin.math.roundToInt

/** Matrices de Machado, Oliveira et Fernandes (2009), sévérité maximale, en sRGB linéaire. */
enum class ColorVision(private val matrix: DoubleArray) {
    PROTANOPIA(doubleArrayOf(
        0.152286, 1.052583, -0.204868,
        0.114503, 0.786281, 0.099216,
        -0.003882, -0.048116, 1.051998,
    )),
    DEUTERANOPIA(doubleArrayOf(
        0.367322, 0.860646, -0.227968,
        0.280085, 0.672501, 0.047413,
        -0.011820, 0.042940, 0.968881,
    )),
    TRITANOPIA(doubleArrayOf(
        1.255528, -0.076749, -0.178779,
        -0.078411, 0.930809, 0.147602,
        0.004733, 0.691367, 0.303900,
    ));

    fun simulate(argb: Int): Int {
        val red = linearSrgb((argb ushr 16) and 255)
        val green = linearSrgb((argb ushr 8) and 255)
        val blue = linearSrgb(argb and 255)
        return (argb and 0xFF000000.toInt()) or
            (project(0, red, green, blue) shl 16) or
            (project(3, red, green, blue) shl 8) or
            project(6, red, green, blue)
    }

    private fun project(row: Int, red: Double, green: Double, blue: Double): Int {
        val linear = (matrix[row] * red + matrix[row + 1] * green + matrix[row + 2] * blue)
            .coerceIn(0.0, 1.0)
        val encoded = if (linear <= 0.0031308) linear * 12.92 else 1.055 * linear.pow(1.0 / 2.4) - 0.055
        return (encoded * 255).roundToInt()
    }
}

private val linearChannels = DoubleArray(256) { channel ->
    val value = channel / 255.0
    if (value <= 0.04045) value / 12.92 else ((value + 0.055) / 1.055).pow(2.4)
}

internal fun linearSrgb(channel: Int): Double = linearChannels[channel]
