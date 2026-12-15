package fr.pilmil.esquisse.engine

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class MemoryBudgetTierTest {

    private val mib = MemoryBudget.MIB

    private fun budget(availMib: Long, largeMb: Int, tier: RamTier) = MemoryBudget.calculate(
        availMemBytes = availMib * mib,
        largeMemoryClassMb = largeMb,
        appBaselineBytes = 60L * mib,
        tier = tier,
    )

    @Test
    fun defaultTierIsTheSmallestAndChangesNothing() {
        val implicit = MemoryBudget.calculate(460L * mib, 512, 60L * mib)
        val explicit = budget(460L, 512, RamTier.RAM_2G)
        assertEquals(explicit, implicit)
        assertEquals(RamTier.RAM_2G, implicit.tier)
        assertEquals(200L * mib, implicit.totalCeilingBytes)
        assertEquals(2048, implicit.canvasWidth)
        assertEquals(2048, implicit.canvasHeight)
    }

    @Test
    fun fourPositionalArgumentsStillBuildAResult() {
        val result = MemoryBudgetResult(200L shl 20, 100L shl 20, 2048, 2048)
        assertEquals(RamTier.RAM_2G, result.tier)
    }

    @Test
    fun smallestTierNeverExceeds200MibWhateverTheDeviceReports() {
        for (availMib in listOf(0L, 100L, 460L, 1_000L, 4_000L, 16_000L)) {
            for (largeMb in listOf(0, 16, 192, 256, 512, 1_024, 4_096)) {
                val result = budget(availMib, largeMb, RamTier.RAM_2G)
                assertTrue("avail=$availMib large=$largeMb", result.totalCeilingBytes <= 200L * mib)
                assertTrue(maxOf(result.canvasWidth, result.canvasHeight) <= 2048)
            }
        }
    }

    @Test
    fun referenceDeviceTotalStaysWithin200Mib() {
        val result = budget(460L, 512, RamTier.RAM_2G)
        val total = 60L * mib + 28L * mib +
            MemoryBudget.gpuTextureBytesForCanvas(result.canvasWidth, result.canvasHeight) +
            result.engineBudgetBytes
        assertTrue(total <= 200L * mib)
        assertTrue(result.engineBudgetBytes >= 40L * mib)
    }

    @Test
    fun fourGigTierRaisesCeilingAndUnlocks3072() {
        val result = budget(1_500L, 512, RamTier.RAM_4G)
        assertEquals(320L * mib, result.totalCeilingBytes)
        assertEquals(3072, result.canvasWidth)
        assertEquals(3072, result.canvasHeight)
        val expectedEngine = 320L * mib - 60L * mib - 28L * mib - MemoryBudget.gpuTextureBytesForCanvas(3072, 3072)
        assertEquals(expectedEngine, result.engineBudgetBytes)
        assertTrue(result.engineBudgetBytes >= MemoryBudget.HD_MIN_ENGINE_BUDGET_BYTES)
        assertTrue(result.engineBudgetBytes > budget(460L, 512, RamTier.RAM_2G).engineBudgetBytes)
        assertEquals(RamTier.RAM_4G, result.tier)
    }

    @Test
    fun sixToEightGigTierUnlocks4096WithAGenerousHeap() {
        val result = budget(3_000L, 1_024, RamTier.RAM_6_8G)
        assertEquals(512L * mib, result.totalCeilingBytes)
        assertEquals(4096, result.canvasWidth)
        assertEquals(4096, result.canvasHeight)
        val expectedEngine = 512L * mib - 60L * mib - 28L * mib - MemoryBudget.gpuTextureBytesForCanvas(4096, 4096)
        assertEquals(expectedEngine, result.engineBudgetBytes)
        assertTrue(result.engineBudgetBytes >= MemoryBudget.HD_MIN_ENGINE_BUDGET_BYTES)
    }

    @Test
    fun heapClassStillLimitsAHighTier() {
        // 0,8 × 512 Mo = 409,6 Mio : sous le plafond de 512 Mio du palier, donc c'est lui qui s'applique.
        val result = budget(3_000L, 512, RamTier.RAM_6_8G)
        assertEquals((512L * mib * 0.80).toLong(), result.totalCeilingBytes)
        assertEquals(4096, result.canvasWidth)
    }

    @Test
    fun twelveGigTierHasTheLargestCeilingAndEngineBudget() {
        val result = budget(6_000L, 1_024, RamTier.RAM_12G)
        assertEquals(768L * mib, result.totalCeilingBytes)
        assertEquals(4096, result.canvasWidth)
        assertTrue(result.engineBudgetBytes > budget(3_000L, 1_024, RamTier.RAM_6_8G).engineBudgetBytes)
    }

    @Test
    fun hdCanvasFallsBackWhenAvailableMemoryIsShort() {
        // 0,45 × 700 Mio = 315 Mio : reste 227 Mio, la toile 4096² (232 Mio de GPU) ne tient pas, la 3072² oui.
        val tight = budget(700L, 1_024, RamTier.RAM_6_8G)
        assertEquals(3072, tight.canvasWidth)
        // 0,45 × 450 Mio = 202,5 Mio : seule la toile par défaut tient.
        val veryTight = budget(450L, 1_024, RamTier.RAM_4G)
        assertEquals(2048, veryTight.canvasWidth)
        assertEquals(2048, veryTight.canvasHeight)
        assertTrue(veryTight.engineBudgetBytes >= MemoryBudget.MIN_ENGINE_BUDGET_BYTES)
    }

    @Test
    fun veryLowMemoryFallsBackToTheScreenCanvasOnAnyTier() {
        for (tier in RamTier.entries) {
            val result = MemoryBudget.calculate(
                availMemBytes = 220L * mib,
                largeMemoryClassMb = 512,
                appBaselineBytes = 60L * mib,
                fallbackWidth = 1920,
                fallbackHeight = 1200,
                tier = tier,
            )
            assertEquals(1920, result.canvasWidth)
            assertEquals(1200, result.canvasHeight)
            assertEquals(MemoryBudget.MIN_ENGINE_BUDGET_BYTES, result.engineBudgetBytes)
        }
    }

    @Test
    fun ceilingNeverShrinksFromOneTierToTheNext() {
        val ceilings = RamTier.entries.map { budget(8_000L, 2_048, it).totalCeilingBytes }
        assertEquals(ceilings.sorted(), ceilings)
        assertEquals(ceilings.distinct(), ceilings)
    }

    @Test
    fun highDefinitionPresetsSurviveTheClampOnlyOnHighTiers() {
        val modest = budget(460L, 512, RamTier.RAM_2G)
        val big = budget(3_000L, 1_024, RamTier.RAM_6_8G)
        assertEquals(2048 to 2048, MemoryBudget.clampDimensionsToBudget(4096, 4096, modest))
        assertEquals(4096 to 4096, MemoryBudget.clampDimensionsToBudget(4096, 4096, big))
        assertEquals(2480 to 3508, MemoryBudget.clampDimensionsToBudget(2480, 3508, big))
        assertTrue(MemoryBudget.clampDimensionsToBudget(2480, 3508, modest).second < 3508)
    }
}
