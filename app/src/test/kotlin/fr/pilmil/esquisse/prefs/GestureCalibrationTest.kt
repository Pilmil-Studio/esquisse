package fr.pilmil.esquisse.prefs

import fr.pilmil.esquisse.input.PressureCurve
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class GestureCalibrationTest {

    private val id = GestureProfiles.DEFAULT_ID
    private val start = GestureProfiles.migrated(25f, PressureCurve.SOFT)

    private fun GestureProfiles.reread() =
        GestureProfiles.decode(encode(), 25f, PressureCurve.LINEAR)

    @Test
    fun appliesMeasuresAndKeepsThemAcrossEncoding() {
        val done = start.calibrated(id, CalibrationMeasure(10, 0.1f to 0.8f, 0.2f to 1.5f)).reread()
        val p = done.byId(id)!!
        assertEquals(10f, p.stabilizationPct, 0f)
        assertEquals(0.1f, p.pressureCurve.minP, 0f)
        assertEquals(0.8f, p.pressureCurve.maxP, 0f)
        assertEquals(PressureCurve.SOFT.y, p.pressureCurve.y, 0f)
        assertEquals(0.2f, p.settings.simSpeedMin, 0f)
        assertEquals(1.5f, p.settings.simSpeedRange, 0f)
    }

    @Test
    fun restoreReturnsToValuesBeforeTheFirstCalibration() {
        val twice = start
            .calibrated(id, CalibrationMeasure(10, 0.1f to 0.8f, 0.2f to 1.5f))
            .calibrated(id, CalibrationMeasure(stabilizationPct = 40))
        assertEquals(0.2f, twice.byId(id)!!.settings.simSpeedMin, 0f)
        val restored = twice.reread().restored(id)
        assertEquals(start.byId(id), restored.byId(id))
    }

    @Test
    fun shownPressureBoundsAreTheSavedOnes() {
        val measure = CalibrationMeasure(pressureBounds = 0.10f to 0.45f)
        val saved = start.calibrated(id, measure).byId(id)!!.pressureCurve
        assertEquals(saved.minP to saved.maxP, measure.effectivePressureBounds)
    }

    @Test
    fun emptyMeasureChangesNothing() {
        assertEquals(start, start.calibrated(id, CalibrationMeasure()))
        assertNull(start.byId(id)!!.calibration)
    }

    @Test
    fun manualEditKeepsTheCalibration() {
        val done = start.calibrated(id, CalibrationMeasure(simSpeed = 0.2f to 1.5f))
        val edited = done.withSettings(id, DrawingSettings(60f, PressureCurve.LINEAR))
        assertEquals(1.5f, edited.byId(id)!!.settings.simSpeedRange, 0f)
    }
}
