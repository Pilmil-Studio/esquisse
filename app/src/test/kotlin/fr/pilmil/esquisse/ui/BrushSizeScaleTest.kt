package fr.pilmil.esquisse.ui

import fr.pilmil.esquisse.engine.EsquisseConstants
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class BrushSizeScaleTest {

    private val allBrushes = ALL_BRUSHES_INCLUDING_ERASER

    @Test
    fun sliderBoundsCorrespondenceForEveryBrush() {
        for (desc in allBrushes) {
            val min = desc.minSizePx
            val max = desc.maxSizePx

            // Aux bornes de la fraction (0.0 et 1.0)
            assertEquals("Fraction 0.0 doit valoir minSize pour ${desc.id}", min, BrushSizeScale.fractionToSize(0f, min, max), 1e-4f)
            assertEquals("Fraction 1.0 doit valoir maxSize pour ${desc.id}", max, BrushSizeScale.fractionToSize(1f, min, max), 1e-4f)

            // Aux bornes de la taille (min et max)
            assertEquals("Taille min doit donner fraction 0.0 pour ${desc.id}", 0f, BrushSizeScale.sizeToFraction(min, min, max), 1e-4f)
            assertEquals("Taille max doit donner fraction 1.0 pour ${desc.id}", 1f, BrushSizeScale.sizeToFraction(max, min, max), 1e-4f)
        }
    }

    @Test
    fun roundTripFidelityAcrossAllFractions() {
        for (desc in allBrushes) {
            val min = desc.minSizePx
            val max = desc.maxSizePx

            for (step in 0..100) {
                val fraction = step / 100f
                val size = BrushSizeScale.fractionToSize(fraction, min, max)
                val roundTripFraction = BrushSizeScale.sizeToFraction(size, min, max)
                assertEquals("Round-trip fraction pour ${desc.id} à $fraction", fraction, roundTripFraction, 1e-3f)

                val roundTripSize = BrushSizeScale.fractionToSize(roundTripFraction, min, max)
                assertEquals("Round-trip size pour ${desc.id} à $size", size, roundTripSize, 1e-3f)
            }
        }
    }

    @Test
    fun nonLinearScaleGivesMorePrecisionToSmallSizes() {
        for (desc in allBrushes) {
            val min = desc.minSizePx
            val max = desc.maxSizePx
            val span = max - min

            // À mi-course du curseur (f = 0.5), la taille doit être à 25% de la plage (f^2 = 0.25)
            val midSize = BrushSizeScale.fractionToSize(0.5f, min, max)
            val expectedMid = min + 0.25f * span
            assertEquals("Taille à mi-course (f=0.5) doit correspondre à min + 0.25*span", expectedMid, midSize, 1e-3f)

            // Ce qui prouve que 50% de la course physique du curseur couvre le premier quart des tailles
            val linearMid = min + 0.5f * span
            assertTrue("L'échelle non linéaire doit allouer plus d'espace aux petites tailles", midSize < linearMid)
        }
    }

    @Test
    fun clampingOutOfBoundsInputs() {
        val min = 2f
        val max = 64f

        assertEquals(min, BrushSizeScale.fractionToSize(-0.5f, min, max), 1e-4f)
        assertEquals(max, BrushSizeScale.fractionToSize(1.5f, min, max), 1e-4f)

        assertEquals(0f, BrushSizeScale.sizeToFraction(0f, min, max), 1e-4f)
        assertEquals(1f, BrushSizeScale.sizeToFraction(100f, min, max), 1e-4f)
    }

    @Test
    fun degenerateRangeHandledGracefully() {
        assertEquals(5f, BrushSizeScale.fractionToSize(0.5f, 5f, 5f), 1e-4f)
        assertEquals(0f, BrushSizeScale.sizeToFraction(5f, 5f, 5f), 1e-4f)
    }
}
