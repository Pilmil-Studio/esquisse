package fr.pilmil.esquisse.canvas

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class IdleGovernorTest {

    private val nominal = 1000.0 / 60.0

    @Test
    fun steadyFramesGiveHalfTheFrameMinusItsCost() {
        val g = IdleGovernor(maxSliceUs = 6_000)
        var t = 0.0
        repeat(120) {
            g.onFrame(t, nominal)
            t += nominal
        }
        assertEquals(1.0, g.factor, 1e-9)
        // 0,5 × 16,67 ms − 2 ms = 6,33 ms, borné à 6 ms.
        assertEquals(6_000, g.budgetUs(nominal, lastFrameCostMs = 2.0))
        // Image chère : 0,5 × 16,67 − 6 = 2,33 ms.
        assertEquals(2_333, g.budgetUs(nominal, lastFrameCostMs = 6.0))
        assertEquals(0, g.missedFrames)
    }

    @Test
    fun budgetNeverLeavesProfileBounds() {
        val g = IdleGovernor(maxSliceUs = 3_000)
        assertEquals(3_000, g.budgetUs(nominal, 0.0))
        assertEquals(IdleGovernor.MIN_SLICE_US, g.budgetUs(nominal, 50.0))
        assertEquals(IdleGovernor.MAX_SLICE_US, IdleGovernor(50_000).maxSliceUs)
        assertEquals(IdleGovernor.MIN_SLICE_US, IdleGovernor(10).maxSliceUs)
    }

    @Test
    fun missedFrameHalvesThenRecoversAfterCalm() {
        val g = IdleGovernor(maxSliceUs = 6_000)
        g.onFrame(0.0, nominal)
        g.onFrame(40.0, nominal)          // 40 ms > 1,5 × 16,7 ms : image manquée
        assertEquals(1, g.missedFrames)
        assertEquals(0.5, g.factor, 1e-9)
        g.onFrame(80.0, nominal)          // seconde manquée
        assertEquals(0.25, g.factor, 1e-9)
        val low = g.budgetUs(nominal, 0.0)
        assertTrue(low < 6_000)

        // Pas de remontée pendant la pénalité d'une seconde.
        var t = 80.0
        while (t < 80.0 + IdleGovernor.PENALTY_MS - nominal) {
            t += nominal
            g.onFrame(t, nominal)
        }
        assertEquals(0.25, g.factor, 1e-9)

        // Puis remontée par paliers de 1,5 toutes les 500 ms, jusqu'à 1.
        repeat(300) {
            t += nominal
            g.onFrame(t, nominal)
        }
        assertEquals(1.0, g.factor, 1e-9)
        assertEquals(6_000, g.budgetUs(nominal, 0.0))
    }

    @Test
    fun factorHasAFloorAndResetClockIgnoresPauses() {
        val g = IdleGovernor(maxSliceUs = 6_000)
        var t = 0.0
        g.onFrame(t, nominal)
        repeat(20) {
            t += 100.0
            g.onFrame(t, nominal)
        }
        assertEquals(IdleGovernor.MIN_FACTOR, g.factor, 1e-9)
        // 8,33 ms × 0,125 ≈ 1,04 ms : proche du plancher, sans passer dessous.
        assertEquals(1_042, g.budgetUs(nominal, 0.0))

        // Après une pause (trait, écran éteint), le premier écart n'est pas compté comme manqué.
        val missed = g.missedFrames
        g.resetFrameClock()
        g.onFrame(t + 5_000.0, nominal)
        assertEquals(missed, g.missedFrames)
    }

    @Test
    fun noOscillationOnConstantFrames() {
        val g = IdleGovernor(maxSliceUs = 4_000)
        var t = 0.0
        val budgets = mutableSetOf<Int>()
        repeat(600) {
            g.onFrame(t, nominal)
            budgets += g.budgetUs(nominal, 1.0)
            t += nominal
        }
        assertEquals(setOf(4_000), budgets)
    }
}
