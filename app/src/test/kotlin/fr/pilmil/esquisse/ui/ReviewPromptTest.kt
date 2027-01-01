package fr.pilmil.esquisse.ui

import fr.pilmil.esquisse.feedback.ReviewPrompt
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ReviewPromptTest {
    @Test fun distinctDays() {
        assertEquals(1, ReviewPrompt.nextCount(0, Long.MIN_VALUE, 100))
        assertEquals(1, ReviewPrompt.nextCount(1, 100, 100))
        assertEquals(1, ReviewPrompt.nextCount(1, 100, 99))
        assertEquals(2, ReviewPrompt.nextCount(1, 100, 120))
        assertEquals(5, ReviewPrompt.nextCount(5, 120, 121))
    }

    @Test fun onlyOnceAfterFiveDays() {
        assertFalse(ReviewPrompt.eligible(4, false))
        assertTrue(ReviewPrompt.eligible(5, false))
        assertFalse(ReviewPrompt.eligible(5, true))
    }
}
