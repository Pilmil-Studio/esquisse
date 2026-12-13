package fr.pilmil.esquisse.prefs

import fr.pilmil.esquisse.input.PressureCurve
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class DrawingDraftTest {
    private val adopted = DrawingSettings(25f, PressureCurve.LINEAR)

    @Test
    fun editingDoesNotWrite() {
        var writes = 0
        val d = DrawingDraft(adopted).editStabilization(70f).editCurve(PressureCurve.of(0.3f, 0.6f))
        assertTrue(d.isDirty)
        assertEquals(adopted, d.adopted)
        assertEquals(0, writes)
        d.cancel().adopt { writes++ }
        assertEquals(0, writes)
    }

    @Test
    fun cancelRestoresPreviousSettingAndWritesNothing() {
        var writes = 0
        val d = DrawingDraft(adopted).editStabilization(90f).toggleCompare().cancel()
        assertEquals(adopted, d.draft)
        assertEquals(adopted, d.shown)
        assertFalse(d.isDirty)
        assertFalse(d.comparing)
        d.adopt { writes++ }
        assertEquals(0, writes)
    }

    @Test
    fun adoptWritesDraftOnceAndBecomesAdopted() {
        val written = mutableListOf<DrawingSettings>()
        val d = DrawingDraft(adopted).editStabilization(55f)
        val after = d.adopt { written += it }
        assertEquals(listOf(DrawingSettings(55f, PressureCurve.LINEAR)), written)
        assertEquals(DrawingSettings(55f, PressureCurve.LINEAR), after.adopted)
        assertFalse(after.isDirty)
        after.adopt { written += it }
        assertEquals(1, written.size)
    }

    @Test
    fun compareTogglesPreviewBetweenAdoptedAndDraft() {
        val d = DrawingDraft(adopted).editStabilization(80f)
        assertEquals(80f, d.shown.stabilizationPct, 0f)
        val c = d.toggleCompare()
        assertEquals(adopted, c.shown)
        assertEquals(80f, c.toggleCompare().shown.stabilizationPct, 0f)
        assertEquals(81f, c.editStabilization(81f).shown.stabilizationPct, 0f)
    }

    @Test
    fun compareIsNoOpWithoutChanges() {
        val d = DrawingDraft(adopted)
        assertFalse(d.toggleCompare().comparing)
    }
}
