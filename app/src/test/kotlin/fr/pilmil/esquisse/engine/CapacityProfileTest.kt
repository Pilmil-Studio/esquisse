package fr.pilmil.esquisse.engine

import fr.pilmil.esquisse.atelier.AtelierCapabilities
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class CapacityProfileTest {

    private val mib = MemoryBudget.MIB
    private val fullHardware = HardwareFeatures(wideColorGamutScreen = true, halfFloatRenderable = true)

    @Test
    fun missingOrInvalidMemoryFallsBackToSmallestTier() {
        assertEquals(RamTier.RAM_2G, RamTier.fromTotalMem(null))
        assertEquals(RamTier.RAM_2G, RamTier.fromTotalMem(0L))
        assertEquals(RamTier.RAM_2G, RamTier.fromTotalMem(-1L))
    }

    @Test
    fun reportedMemoryMapsToEachTier() {
        // SM-T510 : 2 Go annoncés, environ 1,85 Go rapportés ; 3 Go annoncés restent dans le palier modeste.
        assertEquals(RamTier.RAM_2G, RamTier.fromTotalMem(1_850L * mib))
        assertEquals(RamTier.RAM_2G, RamTier.fromTotalMem(2_900L * mib))
        assertEquals(RamTier.RAM_2G, RamTier.fromTotalMem(3_327L * mib))
        assertEquals(RamTier.RAM_4G, RamTier.fromTotalMem(3_328L * mib))
        assertEquals(RamTier.RAM_4G, RamTier.fromTotalMem(3_700L * mib))
        assertEquals(RamTier.RAM_4G, RamTier.fromTotalMem(5_119L * mib))
        assertEquals(RamTier.RAM_6_8G, RamTier.fromTotalMem(5_120L * mib))
        assertEquals(RamTier.RAM_6_8G, RamTier.fromTotalMem(5_600L * mib))
        assertEquals(RamTier.RAM_6_8G, RamTier.fromTotalMem(7_500L * mib))
        assertEquals(RamTier.RAM_6_8G, RamTier.fromTotalMem(10_239L * mib))
        assertEquals(RamTier.RAM_12G, RamTier.fromTotalMem(10_240L * mib))
        assertEquals(RamTier.RAM_12G, RamTier.fromTotalMem(11_200L * mib))
    }

    @Test
    fun speedClassCapsTheMemoryTier() {
        val twelveGb = 11_200L * mib
        assertEquals(RamTier.RAM_4G, RamTier.forDevice(twelveGb, DeviceClass.MODEST))
        assertEquals(RamTier.RAM_4G, RamTier.forDevice(twelveGb, null))
        assertEquals(RamTier.RAM_6_8G, RamTier.forDevice(twelveGb, DeviceClass.STANDARD))
        assertEquals(RamTier.RAM_12G, RamTier.forDevice(twelveGb, DeviceClass.POWERFUL))
    }

    @Test
    fun speedClassNeverRaisesTheMemoryTier() {
        assertEquals(RamTier.RAM_2G, RamTier.forDevice(1_850L * mib, DeviceClass.POWERFUL))
        assertEquals(RamTier.RAM_4G, RamTier.forDevice(3_700L * mib, DeviceClass.POWERFUL))
        assertEquals(RamTier.RAM_2G, RamTier.forDevice(null, DeviceClass.POWERFUL))
    }

    @Test
    fun tierCapacitiesNeverShrinkWithMoreMemory() {
        RamTier.entries.zipWithNext().forEach { (lower, higher) ->
            assertTrue(higher.minTotalMemMib > lower.minTotalMemMib)
            assertTrue(higher.maxBudgetBytes > lower.maxBudgetBytes)
            assertTrue(higher.maxCanvasSide >= lower.maxCanvasSide)
            assertTrue(higher.maxLayers > lower.maxLayers)
            assertTrue(higher.advisedLayers > lower.advisedLayers)
            assertTrue(higher.maxGroupDepth >= lower.maxGroupDepth)
            assertTrue(higher.advisedLayers < higher.maxLayers)
        }
    }

    @Test
    fun canvasSidesAreDescendingAndEndAtTheDefaultCanvas() {
        RamTier.entries.forEach { tier ->
            assertEquals(tier.canvasSides.sortedDescending(), tier.canvasSides)
            assertEquals(MemoryBudget.DEFAULT_CANVAS_SIZE, tier.canvasSides.last())
            assertTrue(tier.maxCanvasSide <= 4096)
        }
    }

    @Test
    fun smallestTierKeepsTheReferenceDeviceLimits() {
        val tier = RamTier.RAM_2G
        assertEquals(MemoryBudget.MAX_BUDGET_BYTES, tier.maxBudgetBytes)
        assertEquals(200L * mib, tier.maxBudgetBytes)
        assertEquals(listOf(MemoryBudget.DEFAULT_CANVAS_SIZE), tier.canvasSides)
        assertEquals(4, tier.maxGroupDepth)
        assertEquals(mib, tier.groupBufferBytes)
        assertEquals(AtelierCapabilities.ADVISED_LAYERS_MODEST, tier.advisedLayers)
    }

    @Test
    fun advisedLayersStayAlignedWithTheAtelierThresholds() {
        assertEquals(AtelierCapabilities.ADVISED_LAYERS_STANDARD, RamTier.RAM_4G.advisedLayers)
        assertEquals(AtelierCapabilities.ADVISED_LAYERS_POWERFUL, RamTier.RAM_6_8G.advisedLayers)
    }

    @Test
    fun groupDepthIsBoundedPerTier() {
        assertEquals(4, RamTier.RAM_2G.maxGroupDepth)
        assertEquals(6, RamTier.RAM_4G.maxGroupDepth)
        assertEquals(8, RamTier.RAM_6_8G.maxGroupDepth)
        assertEquals(8, RamTier.RAM_12G.maxGroupDepth)
        // Un tampon 256×256 RGBA8 par niveau : 1 Mio à la profondeur 4, 2 Mio à la profondeur 8.
        assertEquals(1L * mib, RamTier.RAM_2G.groupBufferBytes)
        assertEquals(2L * mib, RamTier.RAM_6_8G.groupBufferBytes)
    }

    @Test
    fun referenceDeviceProfileUnlocksNothing() {
        val profile = CapacityProfile.resolve(1_850L * mib, DeviceClass.MODEST, fullHardware)
        assertEquals(RamTier.RAM_2G, profile.tier)
        assertEquals(RamTier.RAM_2G.maxLayers, profile.maxLayers)
        assertEquals(2048, profile.maxCanvasSide)
        assertEquals(4, profile.maxGroupDepth)
        assertFalse(profile.extendedColor16Bit)
        assertFalse(profile.displayP3)
    }

    @Test
    fun unknownInputsGiveTheSmallestProfile() {
        val profile = CapacityProfile.resolve(null, null)
        assertEquals(RamTier.RAM_2G, profile.tier)
        assertEquals(DeviceClass.MODEST, profile.deviceClass)
        assertEquals(RamTier.RAM_2G.groupBufferBytes, profile.groupBufferBytes)
        assertFalse(profile.extendedColor16Bit)
        assertFalse(profile.displayP3)
    }

    @Test
    fun midRangeTabletUnlocksP3ButNot16Bit() {
        val profile = CapacityProfile.resolve(3_700L * mib, DeviceClass.STANDARD, fullHardware)
        assertEquals(RamTier.RAM_4G, profile.tier)
        assertEquals(3072, profile.maxCanvasSide)
        assertEquals(6, profile.maxGroupDepth)
        assertTrue(profile.displayP3)
        assertFalse(profile.extendedColor16Bit)
    }

    @Test
    fun highEndTabletUnlocksExtendedColor() {
        val profile = CapacityProfile.resolve(7_500L * mib, DeviceClass.STANDARD, fullHardware)
        assertEquals(RamTier.RAM_6_8G, profile.tier)
        assertEquals(4096, profile.maxCanvasSide)
        assertEquals(8, profile.maxGroupDepth)
        assertTrue(profile.displayP3)
        assertTrue(profile.extendedColor16Bit)
    }

    @Test
    fun largestTierNeedsPowerfulClass() {
        val powerful = CapacityProfile.resolve(11_200L * mib, DeviceClass.POWERFUL, fullHardware)
        assertEquals(RamTier.RAM_12G, powerful.tier)
        assertEquals(RamTier.RAM_12G.maxLayers, powerful.maxLayers)
        val standard = CapacityProfile.resolve(11_200L * mib, DeviceClass.STANDARD, fullHardware)
        assertEquals(RamTier.RAM_6_8G, standard.tier)
    }

    @Test
    fun colorOptionsNeedTheHardwareToo() {
        val noHalfFloat = CapacityProfile.resolve(
            7_500L * mib, DeviceClass.STANDARD, HardwareFeatures(wideColorGamutScreen = true),
        )
        assertFalse(noHalfFloat.extendedColor16Bit)
        assertTrue(noHalfFloat.displayP3)
        val noWideScreen = CapacityProfile.resolve(
            7_500L * mib, DeviceClass.STANDARD, HardwareFeatures(halfFloatRenderable = true),
        )
        assertTrue(noWideScreen.extendedColor16Bit)
        assertFalse(noWideScreen.displayP3)
    }

    @Test
    fun modestClassNeverGetsColorOptions() {
        val profile = CapacityProfile.resolve(7_500L * mib, DeviceClass.MODEST, fullHardware)
        assertEquals(RamTier.RAM_4G, profile.tier)
        assertFalse(profile.extendedColor16Bit)
        assertFalse(profile.displayP3)
    }

    @Test
    fun layerAndGroupDepthGatesFollowTheTier() {
        val profile = CapacityProfile.resolve(1_850L * mib, DeviceClass.MODEST)
        assertTrue(profile.canAddLayer(profile.maxLayers - 1))
        assertFalse(profile.canAddLayer(profile.maxLayers))
        assertTrue(profile.allowsGroupDepth(1))
        assertTrue(profile.allowsGroupDepth(4))
        assertFalse(profile.allowsGroupDepth(5))
        assertFalse(profile.allowsGroupDepth(0))
    }

    @Test
    fun tierIdsAreUniqueAndStable() {
        assertEquals(listOf("2go", "4go", "6-8go", "12go-plus"), RamTier.entries.map { it.id })
    }
}
