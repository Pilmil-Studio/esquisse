package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.DeviceClass
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class AtelierCapabilitiesTest {
    private fun budget(w: Int, h: Int) = MemoryBudgetResult(200L shl 20, 100L shl 20, w, h)

    @Test
    fun modestDeviceHasNoHighDefPresetEvenWithLargeBudget() {
        val caps = AtelierCapabilities.of(DeviceClass.MODEST, budget(4096, 4096))
        assertTrue(caps.isModestDevice)
        assertTrue(caps.highDefPresets.isEmpty())
        assertEquals(AtelierCapabilities.ADVISED_LAYERS_MODEST, caps.advisedLayerCount)
    }

    @Test
    fun currentBudgetCeilingOffersNoHighDef() {
        assertTrue(AtelierCapabilities.of(DeviceClass.POWERFUL, budget(2048, 2048)).highDefPresets.isEmpty())
    }

    @Test
    fun largeBudgetOffersBothPresetsOnCapableDevice() {
        val caps = AtelierCapabilities.of(DeviceClass.POWERFUL, budget(4096, 4096))
        assertFalse(caps.isModestDevice)
        assertEquals(listOf(HighDefPreset.A4_300DPI, HighDefPreset.SQUARE_4096), caps.highDefPresets)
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
