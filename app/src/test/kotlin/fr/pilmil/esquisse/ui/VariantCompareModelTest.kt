package fr.pilmil.esquisse.ui

import org.junit.Assert.assertEquals
import org.junit.Test

class VariantCompareModelTest {

    @Test
    fun `computeRenderSize caps longest side to maxSide while preserving aspect ratio`() {
        assertEquals(1024 to 512, VariantCompareModel.computeRenderSize(4096, 2048))
        assertEquals(800 to 600, VariantCompareModel.computeRenderSize(800, 600))
        assertEquals(0 to 0, VariantCompareModel.computeRenderSize(0, 600))
    }

    @Test
    fun `clampSplit and clampZoom keep values in safe bounds`() {
        assertEquals(VariantCompareModel.MIN_SPLIT, VariantCompareModel.clampSplit(-0.5f), 0.0001f)
        assertEquals(VariantCompareModel.MAX_SPLIT, VariantCompareModel.clampSplit(1.5f), 0.0001f)
        assertEquals(0.5f, VariantCompareModel.clampSplit(Float.NaN), 0.0001f)
        assertEquals(VariantCompareModel.MIN_ZOOM, VariantCompareModel.clampZoom(0.2f), 0.0001f)
        assertEquals(VariantCompareModel.MAX_ZOOM, VariantCompareModel.clampZoom(12f), 0.0001f)
    }
}
