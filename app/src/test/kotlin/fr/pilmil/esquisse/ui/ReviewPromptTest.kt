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

    @Test fun exportBeforeFifthDay() {
        assertFalse(ReviewPrompt.eligible(4, exported = true, done = false, play = true))
        assertTrue(ReviewPrompt.eligible(5, exported = true, done = false, play = true))
    }

    @Test fun exportAfterFifthDay() {
        assertFalse(ReviewPrompt.eligible(5, exported = false, done = false, play = true))
        assertTrue(ReviewPrompt.eligible(5, exported = true, done = false, play = true))
    }

    @Test fun noRepeatOrNonPlayInvitation() {
        assertFalse(ReviewPrompt.eligible(5, exported = true, done = true, play = true))
        assertFalse(ReviewPrompt.eligible(5, exported = true, done = false, play = false))
    }
}
