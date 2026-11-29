package fr.pilmil.esquisse.engine

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class MemoryBudgetTest {

    @Test
    fun smT510ProfileCapsAt200MibAndSelects2048Canvas() {
        val result = MemoryBudget.calculate(
            availMemBytes = 460L * MemoryBudget.MIB,
            largeMemoryClassMb = 512,
            appBaselineBytes = 60L * MemoryBudget.MIB,
        )

        assertEquals(200L * MemoryBudget.MIB, result.totalCeilingBytes)
        assertEquals(2048, result.canvasWidth)
        assertEquals(2048, result.canvasHeight)
        assertTrue(result.engineBudgetBytes >= 40L * MemoryBudget.MIB)
    }

    @Test
    fun lowAvailableMemoryFallsBackToScreenCanvasSize() {
        // 0.45 * 220 Mo = 99 Mo -> après base (60 Mo) + affichage (28 Mo), il reste 11 Mo < textures 2048²
        val result = MemoryBudget.calculate(
            availMemBytes = 220L * MemoryBudget.MIB,
            largeMemoryClassMb = 512,
            appBaselineBytes = 60L * MemoryBudget.MIB,
            fallbackWidth = 1920,
            fallbackHeight = 1200,
        )

        assertEquals((220L * MemoryBudget.MIB * 0.45).toLong(), result.totalCeilingBytes)
        assertEquals(1920, result.canvasWidth)
        assertEquals(1200, result.canvasHeight)
        assertEquals(MemoryBudget.MIN_ENGINE_BUDGET_BYTES, result.engineBudgetBytes)
    }

    @Test
    fun largeMemoryClassCapIsAppliedWhenSmallest() {
        val result192 = MemoryBudget.calculate(
            availMemBytes = 2048L * MemoryBudget.MIB,
            largeMemoryClassMb = 192,
            appBaselineBytes = 60L * MemoryBudget.MIB,
        )
        assertEquals((192L * MemoryBudget.MIB * 0.80).toLong(), result192.totalCeilingBytes)
        assertEquals(1920, result192.canvasWidth)
        assertEquals(1200, result192.canvasHeight)

        val result220 = MemoryBudget.calculate(
            availMemBytes = 2048L * MemoryBudget.MIB,
            largeMemoryClassMb = 220,
            appBaselineBytes = 60L * MemoryBudget.MIB,
        )
        assertEquals((220L * MemoryBudget.MIB * 0.80).toLong(), result220.totalCeilingBytes)
        assertEquals(2048, result220.canvasWidth)
        assertEquals(2048, result220.canvasHeight)
    }
}
