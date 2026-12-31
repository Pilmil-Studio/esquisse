package fr.pilmil.esquisse.color

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

class GamutMaskTest {
    @Test
    fun nonePresetAllowsEveryColor() {
        val spec = GamutMaskSpec(GamutMaskPreset.NONE, rotationDeg = 45f, locked = true)
        assertFalse(spec.isActive)
        assertTrue(GamutMask.polygonPoints(spec).isEmpty())
        assertTrue(GamutMask.contains(spec, 120f, 1f))
        assertEquals(120f to 1f, GamutMask.clampToGamut(spec, 120f, 1f))
    }

    @Test
    fun triadAcceptsInsideAndProjectsOutsideBackInside() {
        val spec = GamutMaskSpec(GamutMaskPreset.ATMOSPHERIC_TRIAD, rotationDeg = 0f, locked = true)
        assertTrue(GamutMask.contains(spec, 0f, 0.5f))
        assertFalse(GamutMask.contains(spec, 90f, 1f))
        val (clampedH, clampedS) = GamutMask.clampToGamut(spec, 90f, 1f)
        assertTrue(GamutMask.contains(spec, clampedH, clampedS))
        assertTrue(clampedS < 1f)
    }

    @Test
    fun rotationMovesIncludedHueSector() {
        val base = GamutMaskSpec(GamutMaskPreset.COMPLEMENTARY_BAND, rotationDeg = 0f)
        val rotated = base.copy(rotationDeg = 90f)
        assertTrue(GamutMask.contains(base, 0f, 0.8f))
        assertFalse(GamutMask.contains(base, 90f, 0.8f))
        assertTrue(GamutMask.contains(rotated, 90f, 0.8f))
        assertFalse(GamutMask.contains(rotated, 0f, 0.8f))
    }

    @Test
    fun allActivePresetsHaveConvexPolygonsContainingCenterOrProjectablePoints() {
        for (preset in GamutMaskPreset.entries) {
            if (preset == GamutMaskPreset.NONE) continue
            val spec = GamutMaskSpec(preset, rotationDeg = 30f, locked = true)
            assertTrue(GamutMask.polygonPoints(spec).size >= 3)
            val (h, s) = GamutMask.clampToGamut(spec, 215f, 1f)
            assertTrue(GamutMask.contains(spec, h, s))
        }
    }
}
