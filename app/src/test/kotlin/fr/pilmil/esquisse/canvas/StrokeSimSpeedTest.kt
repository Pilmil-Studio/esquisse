package fr.pilmil.esquisse.canvas

import fr.pilmil.esquisse.input.PressureCurve
import fr.pilmil.esquisse.prefs.CalibrationMeasure
import fr.pilmil.esquisse.prefs.GestureProfiles
import org.junit.Assert.assertEquals
import org.junit.Test

class StrokeSimSpeedTest {

    private val profiles = GestureProfiles.migrated(25f, PressureCurve.LINEAR)
        .created("Stylet")
        .let { it.selected(true, it.profiles.last().id) }
        .calibrated(GestureProfiles.DEFAULT_ID, CalibrationMeasure(simSpeed = 0.2f to 1.5f))

    @Test
    fun firstStrokeAfterEachToolSwitchOpensWithItsOwnRange() {
        var engineRange = 0f to 0f
        val opened = mutableListOf<Pair<Float, Float>>()
        for (isStylus in listOf(true, false, true, false)) {
            val batch = StrokeRenderBatch().apply { takeSimSpeed(profiles, isStylus) }
            batch.beginWithSimSpeed({ min, range -> engineRange = min to range; 0 }) {
                opened += engineRange
                0
            }
        }
        assertEquals(listOf(0f to 0f, 0.2f to 1.5f, 0f to 0f, 0.2f to 1.5f), opened)
    }
}
