package fr.pilmil.esquisse.ui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class VariantSideBySideModelTest {
    @Test
    fun previewSizeFitsWithinMaxSideKeepingAspectRatio() {
        assertEquals(800 to 600, VariantSideBySideModel.previewSize(800, 600, 1024))
        assertEquals(1024 to 512, VariantSideBySideModel.previewSize(4096, 2048, 1024))
        assertEquals(512 to 1024, VariantSideBySideModel.previewSize(2048, 4096, 1024))
        assertEquals(0 to 0, VariantSideBySideModel.previewSize(0, 100))
    }

    @Test
    fun clampsCurtainAndZoomSafely() {
        assertEquals(VariantSideBySideModel.MIN_CURTAIN, VariantSideBySideModel.clampCurtain(-1f), 0f)
        assertEquals(VariantSideBySideModel.MAX_CURTAIN, VariantSideBySideModel.clampCurtain(2f), 0f)
        assertEquals(0.5f, VariantSideBySideModel.clampCurtain(Float.NaN), 0f)
        assertEquals(VariantSideBySideModel.MIN_ZOOM, VariantSideBySideModel.clampZoom(0.2f), 0f)
        assertEquals(VariantSideBySideModel.MAX_ZOOM, VariantSideBySideModel.clampZoom(99f), 0f)
        assertEquals(VariantSideBySideModel.MIN_ZOOM, VariantSideBySideModel.clampZoom(Float.POSITIVE_INFINITY), 0f)
    }

    @Test
    fun detectsCenterCrossingForHapticDetent() {
        assertTrue(VariantSideBySideModel.crossedCenter(0.45f, 0.52f))
        assertTrue(VariantSideBySideModel.crossedCenter(0.55f, 0.50f))
        assertFalse(VariantSideBySideModel.crossedCenter(0.20f, 0.40f))
        assertFalse(VariantSideBySideModel.crossedCenter(0.60f, 0.80f))
    }
}
