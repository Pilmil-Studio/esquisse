package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.PresentFlags
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class DisplayNegativeTest {
    @Test
    fun negativeTogglesAndSurvivesSaveAndRestore() {
        val on = DisplayOptions().toggleNegative()
        assertTrue(on.negative)
        assertEquals(on, DisplayOptions.fromList(on.toList()))
        assertFalse(on.toggleNegative().negative)
    }

    @Test
    fun aStateSavedWithoutTheNegativeFieldStillRestores() {
        val old = DisplayOptions(grayscale = true).toList().take(9)
        assertEquals(DisplayOptions(grayscale = true), DisplayOptions.fromList(old))
    }

    @Test
    fun grayscaleAndNegativeAreIndependentEngineBits() {
        assertEquals(0, PresentFlags.of(grayscale = false, negative = false))
        assertEquals(1, PresentFlags.of(grayscale = true, negative = false))
        assertEquals(2, PresentFlags.of(grayscale = false, negative = true))
        assertEquals(3, PresentFlags.of(grayscale = true, negative = true))
    }
}
