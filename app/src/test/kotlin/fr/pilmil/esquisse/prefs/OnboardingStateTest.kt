package fr.pilmil.esquisse.prefs

import fr.pilmil.esquisse.input.GestureEvent
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class OnboardingStateTest {

    @Test
    fun fullOnboardingFlowChecksOffThreeGesturesAndOffersIcebreaker() {
        var state = OnboardingState()
        assertEquals(OnboardingStep.WELCOME, state.step)

        state = state.updatePreferences(
            handedness = Handedness.LEFT_HANDED,
            inputProfile = InputProfile.PRESSURE_STYLUS,
        ).startSandbox()
        assertEquals(OnboardingStep.SANDBOX, state.step)
        assertFalse(state.allGesturesCompleted)

        state = state.onGestureEvent(GestureEvent.StrokeStarted)
        assertTrue(state.hasDrawnStroke)
        assertFalse(state.allGesturesCompleted)

        state = state.onGestureEvent(GestureEvent.TwoFingerUndo)
        assertTrue(state.hasUndoneTwoFingers)
        assertFalse(state.allGesturesCompleted)

        state = state.onGestureEvent(GestureEvent.CanvasTransformed)
        assertTrue(state.hasTransformedCanvas)
        assertTrue(state.allGesturesCompleted)

        state = state.finishSandbox()
        assertEquals(OnboardingStep.ICEBREAKER_CHOICE, state.step)

        state = state.chooseIcebreaker()
        assertEquals(OnboardingStep.COMPLETED, state.step)
        assertTrue(state.icebreakerActive)

        state = state.dismissIcebreaker()
        assertFalse(state.icebreakerActive)
    }

    @Test
    fun skipWelcomeUsesDefaultsAndCompletes() {
        val skipped = OnboardingState(
            handedness = Handedness.LEFT_HANDED,
            inputProfile = InputProfile.PRESSURE_STYLUS,
        ).skipWelcome()

        assertEquals(OnboardingStep.COMPLETED, skipped.step)
        assertEquals(Handedness.RIGHT_HANDED, skipped.handedness)
        assertEquals(InputProfile.FINGER_OR_SIMPLE_STYLUS, skipped.inputProfile)
        assertFalse(skipped.icebreakerActive)
    }

    @Test
    fun replayGesturesReturnsToCompletedWithoutIcebreakerChoice() {
        var state = OnboardingState(step = OnboardingStep.COMPLETED).replayGestures()
        assertEquals(OnboardingStep.SANDBOX, state.step)
        assertTrue(state.replayMode)

        state = state
            .onGestureEvent(GestureEvent.StrokeStarted)
            .onGestureEvent(GestureEvent.TwoFingerUndo)
            .onGestureEvent(GestureEvent.CanvasTransformed)
            .finishSandbox()

        assertEquals(OnboardingStep.COMPLETED, state.step)
        assertFalse(state.replayMode)
    }

    @Test
    fun recentColorsListCapsAtEightAndDeduplicates() {
        var colors = UserPrefsData.DEFAULT_RECENT_COLORS
        val custom = 0xFFAA5533.toInt()
        colors = UserPrefsData.pushRecentColor(colors, custom)
        assertEquals(8, colors.size)
        assertEquals(custom, colors.first())

        val second = 0xFF112233.toInt()
        colors = UserPrefsData.pushRecentColor(colors, second)
        colors = UserPrefsData.pushRecentColor(colors, custom)
        assertEquals(8, colors.size)
        assertEquals(custom, colors.first())
        assertEquals(1, colors.count { it == custom })
    }
}
