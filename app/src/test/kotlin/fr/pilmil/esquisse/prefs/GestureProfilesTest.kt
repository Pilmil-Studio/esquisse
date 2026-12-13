package fr.pilmil.esquisse.prefs

import fr.pilmil.esquisse.input.PressureCurve
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Test

class GestureProfilesTest {
    private val curve = PressureCurve.of(0.4f, 0.7f, 0.1f, 0.9f)

    @Test
    fun migrationKeepsLegacyValuesForFingerAndStylus() {
        val p = GestureProfiles.decode(null, 37f, curve)
        assertEquals(1, p.profiles.size)
        assertEquals(DrawingSettings(37f, curve), p.effectiveFor(false).settings)
        assertEquals(DrawingSettings(37f, curve), p.effectiveFor(true).settings)
        val data = UserPrefsData(stabilizationPct = 37f, pressureCurve = curve)
        assertEquals(DrawingSettings(37f, curve), data.effectiveFor(false))
        assertEquals(DrawingSettings(37f, curve), data.effectiveFor(true))
    }

    @Test
    fun defaultsMatchTodayWhenNothingStored() {
        val data = UserPrefsData()
        val e = data.effectiveFor(true)
        assertEquals(UserPrefsData.DEFAULT_STABILIZATION_PCT, e.stabilizationPct, 0f)
        assertTrue(e.pressureCurve.isLinear)
    }

    @Test
    fun adoptedValuesSurviveEncodeDecode() {
        var p = GestureProfiles.migrated(25f, PressureCurve.LINEAR)
        p = p.created("Encre; fine=1, \"ok\"", p.profiles.first().id)
        val id = p.profiles.last().id
        p = p.withSettings(id, DrawingSettings(60f, curve)).selected(true, id)
        val back = GestureProfiles.decode(p.encode(), 0f, PressureCurve.LINEAR)
        assertEquals(p, back)
        assertEquals("Encre; fine=1, \"ok\"", back.byId(id)!!.name)
        assertEquals(60f, back.effectiveFor(true).stabilizationPct, 0f)
        assertEquals(25f, back.effectiveFor(false).stabilizationPct, 0f)
    }

    @Test
    fun fingerAndStylusAreIndependent() {
        var p = GestureProfiles.migrated(25f, PressureCurve.LINEAR).created("B")
        val b = p.profiles.last().id
        p = p.selected(true, b)
        assertEquals(GestureProfiles.DEFAULT_ID, p.activeForFinger)
        assertEquals(b, p.activeForStylus)
        p = p.selected(false, b).selected(true, GestureProfiles.DEFAULT_ID)
        assertEquals(b, p.activeForFinger)
        assertEquals(GestureProfiles.DEFAULT_ID, p.activeForStylus)
    }

    @Test
    fun lastProfileCannotBeDeleted() {
        val p = GestureProfiles.migrated(25f, PressureCurve.LINEAR)
        assertFalse(p.canDelete)
        assertSame(p, p.deleted(GestureProfiles.DEFAULT_ID))
    }

    @Test
    fun deletingReassignsToolsUsingIt() {
        var p = GestureProfiles.migrated(25f, PressureCurve.LINEAR).created("B")
        val b = p.profiles.last().id
        p = p.selected(true, b).deleted(b)
        assertEquals(1, p.profiles.size)
        assertEquals(GestureProfiles.DEFAULT_ID, p.activeForStylus)
    }

    @Test
    fun renameKeepsOldNameWhenBlank() {
        val p = GestureProfiles.migrated(25f, PressureCurve.LINEAR, "Base")
        assertEquals("Base", p.renamed(GestureProfiles.DEFAULT_ID, "   ").profiles.first().name)
        assertEquals("Neuf", p.renamed(GestureProfiles.DEFAULT_ID, " Neuf ").profiles.first().name)
    }

    @Test
    fun corruptedStringFallsBackToLegacyValues() {
        val expected = GestureProfiles.migrated(42f, curve)
        listOf("n'importe quoi", "P1", "P1;F=x;S=y;P=a,b", "P1;P=a,Nom,NaN,0.5,0.5,0,1", "P2;P=a,N,1,0.5,0.5,0,1", ";;;").forEach {
            assertEquals(it, expected, GestureProfiles.decode(it, 42f, curve))
        }
    }

    @Test
    fun partiallyCorruptedKeepsValidProfilesAndRepairsActiveIds() {
        val raw = "P1;F=ghost;S=b;P=a,A,10.0,0.5,0.5,0.0,1.0;P=bad;P=b,B%20b,20.0,0.5,0.5,0.0,1.0;P=a,Dup,5.0,0.5,0.5,0.0,1.0"
        val p = GestureProfiles.decode(raw, 99f, PressureCurve.LINEAR)
        assertEquals(listOf("a", "b"), p.profiles.map { it.id })
        assertEquals("a", p.activeForFinger)
        assertEquals("b", p.activeForStylus)
        assertEquals("B b", p.byId("b")!!.name)
    }
}
