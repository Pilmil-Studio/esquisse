package fr.pilmil.esquisse.color

import kotlin.test.Test
import kotlin.test.assertEquals

class ColorVisionTest {
    @Test
    fun simulatesRedInLinearLightAndPreservesAlpha() {
        val red = 0x7FFF0000
        assertEquals(0x7F6D5F00, ColorVision.PROTANOPIA.simulate(red))
        assertEquals(0x7FA39000, ColorVision.DEUTERANOPIA.simulate(red))
        assertEquals(0x7FFF000F, ColorVision.TRITANOPIA.simulate(red))
    }

    @Test
    fun preservesNeutralColors() {
        for (simulation in ColorVision.entries) {
            assertEquals(0, simulation.simulate(0))
            assertEquals(0xFF848484.toInt(), simulation.simulate(0xFF848484.toInt()))
            assertEquals(-1, simulation.simulate(-1))
        }
    }
}
