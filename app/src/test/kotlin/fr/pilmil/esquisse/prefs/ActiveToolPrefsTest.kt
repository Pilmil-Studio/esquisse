package fr.pilmil.esquisse.prefs

import fr.pilmil.esquisse.engine.EsquisseConstants
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Test

class ActiveToolPrefsTest {
    @Test
    fun defaultToolIsPencilWithoutEraser() {
        val d = UserPrefsData()
        assertEquals(EsquisseConstants.BRUSH_PENCIL, d.activeBrush)
        assertFalse(d.eraserSelected)
    }
}
