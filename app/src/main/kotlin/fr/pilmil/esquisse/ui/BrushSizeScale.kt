package fr.pilmil.esquisse.ui

import kotlin.math.max
import kotlin.math.sqrt

/**
 * Fonctions de conversion non-linéaire (quadratique / racine carrée)
 * pour le curseur de taille de brosse, offrant une plus grande précision
 * dans les petites tailles (traits fins) tout en couvrant de larges rayons.
 */
object BrushSizeScale {

    /**
     * Convertit une position normalisée de curseur (0.0..1.0) en rayon en pixels (minSizePx..maxSizePx)
     * selon une fonction quadratique : radius = min + fraction^2 * (max - min).
     */
    fun fractionToSize(fraction: Float, minSizePx: Float, maxSizePx: Float): Float {
        val f = fraction.coerceIn(0f, 1f)
        val span = max(0f, maxSizePx - minSizePx)
        return minSizePx + (f * f) * span
    }

    /**
     * Convertit un rayon en pixels (minSizePx..maxSizePx) en position normalisée de curseur (0.0..1.0)
     * via la réciproque racine carrée : fraction = sqrt((radius - min) / (max - min)).
     */
    fun sizeToFraction(sizePx: Float, minSizePx: Float, maxSizePx: Float): Float {
        val span = maxSizePx - minSizePx
        if (span <= 1e-4f) return 0f
        val normalized = ((sizePx - minSizePx) / span).coerceIn(0f, 1f)
        return sqrt(normalized)
    }
}
