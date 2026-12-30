package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.DeviceClass
import fr.pilmil.esquisse.engine.DeviceClassifier
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import fr.pilmil.esquisse.engine.RamTier
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class AtelierCapabilitiesTest {
    private fun budget(w: Int, h: Int, tier: RamTier = RamTier.RAM_2G) =
        MemoryBudgetResult(tier.maxBudgetBytes, 100L shl 20, w, h, tier)

    @Test
    fun modestDeviceHasNoHighDefPresetEvenWithLargeBudget() {
        val caps = AtelierCapabilities.of(DeviceClass.MODEST, budget(4096, 4096))
        assertTrue(caps.isModestDevice)
        assertTrue(caps.highDefPresets.isEmpty())
        assertEquals(AtelierCapabilities.ADVISED_LAYERS_MODEST, caps.advisedLayerCount)
        assertEquals(60, caps.maxDrawingHz)
        assertEquals(8, caps.cacheBudgetMib)
    }

    @Test
    fun currentBudgetCeilingOffersNoHighDef() {
        assertTrue(AtelierCapabilities.of(DeviceClass.POWERFUL, budget(2048, 2048)).highDefPresets.isEmpty())
    }

    @Test
    fun largeBudgetOffersBothPresetsOnCapableDevice() {
        val caps = AtelierCapabilities.of(DeviceClass.POWERFUL, budget(4096, 4096, RamTier.RAM_6_8G))
        assertFalse(caps.isModestDevice)
        assertEquals(listOf(HighDefPreset.A4_300DPI, HighDefPreset.SQUARE_4096), caps.highDefPresets)
        assertEquals(AtelierCapabilities.ADVISED_LAYERS_POWERFUL, caps.advisedLayerCount)
        assertEquals(144, caps.maxDrawingHz)
        assertEquals(64, caps.cacheBudgetMib)
    }

    @Test
    fun ultraRamTierUnlocks64AdvisedLayersOnPowerfulDevice() {
        val caps = AtelierCapabilities.of(DeviceClass.POWERFUL, budget(4096, 4096, RamTier.RAM_12G))
        assertEquals(AtelierCapabilities.ADVISED_LAYERS_ULTRA, caps.advisedLayerCount)
        assertEquals(64, caps.advisedLayerCount)
    }

    @Test
    fun drawingFrameRateSelectionRespectsDeviceClassCap() {
        val rates = listOf(60f, 90f, 120f, 144f)
        assertEquals(60f, DeviceClassifier.selectDrawingFrameRateHz(DeviceClass.MODEST, rates), 0f)
        assertEquals(90f, DeviceClassifier.selectDrawingFrameRateHz(DeviceClass.STANDARD, rates), 0f)
        assertEquals(144f, DeviceClassifier.selectDrawingFrameRateHz(DeviceClass.POWERFUL, rates), 0f)
        assertEquals(120f, DeviceClassifier.selectDrawingFrameRateHz(DeviceClass.POWERFUL, listOf(60f, 120f)), 0f)
        assertEquals(60f, DeviceClassifier.selectDrawingFrameRateHz(DeviceClass.STANDARD, listOf(60f)), 0f)
    }

    @Test
    fun presetsNeverExceedClamp() {
        val caps = AtelierCapabilities.of(DeviceClass.STANDARD, budget(3600, 3600))
        assertEquals(listOf(HighDefPreset.A4_300DPI), caps.highDefPresets)
        caps.highDefPresets.forEach { assertTrue(AtelierCapabilities.fitsBudget(it.width, it.height, budget(3600, 3600))) }
    }

    @Test
    fun layerWarningIsNonBlockingThreshold() {
        val caps = AtelierCapabilities.of(DeviceClass.STANDARD, budget(2048, 2048))
        assertFalse(caps.shouldWarnLayerCount(16))
        assertTrue(caps.shouldWarnLayerCount(17))
        assertTrue(AtelierCapabilities.advisedLayerCount(DeviceClass.POWERFUL) > caps.advisedLayerCount)
    }
}
