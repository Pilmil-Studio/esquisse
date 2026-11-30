package fr.pilmil.esquisse.prefs

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Test

class ShadingPreferencesTest {

    @Test
    fun shadingIsOffByDefaultAtSixtyDegrees() {
        val data = UserPrefsData()
        assertFalse(data.shadingMode)
        assertEquals(60f, data.shadingAngleDeg, 1e-4f)
    }

    @Test
    fun angleIsConvertedToRadians() {
        assertEquals(1.0472f, UserPrefsData.shadingAngleRad(60f), 1e-3f)
        assertEquals(0.5236f, UserPrefsData.shadingAngleRad(30f), 1e-3f)
    }

    @Test
    fun angleIsClampedToThirtyToSeventyFiveDegrees() {
        assertEquals(UserPrefsData.shadingAngleRad(30f), UserPrefsData.shadingAngleRad(5f), 1e-6f)
        assertEquals(UserPrefsData.shadingAngleRad(75f), UserPrefsData.shadingAngleRad(120f), 1e-6f)
    }
}
