package fr.pilmil.esquisse.ui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class InnovationsUiStateTest {

    @Test
    fun defaultStateIsOptInOff() {
        val state = AtelierInnovationsState()
        assertFalse(state.spectralMix)
        assertFalse(state.activePaperKneaded)
        assertFalse(state.dryAccumulation)
        assertFalse(state.impastoRelief)
        assertFalse(state.organicSymmetry)
        assertFalse(state.gestureGuides)
        assertFalse(state.gapTolerantFill)
        assertFalse(state.studioMirrorBw)
        assertFalse(state.studioMirrorNeg)
        assertFalse(state.liveThumbnailEnabled)
        assertFalse(state.comicGridEnabled)
        assertEquals(ProportionGridMode.NONE, state.proportionGrid)
        assertEquals(HarmonyChoice.ZORN, state.selectedHarmony)
    }

    @Test
    fun copyPreservesAndUpdatesFlagsIndependently() {
        val updated = AtelierInnovationsState().copy(
            spectralMix = true,
            impastoRelief = true,
            proportionGrid = ProportionGridMode.GOLDEN,
            selectedHarmony = HarmonyChoice.COMPLEMENTARY,
        )
        assertTrue(updated.spectralMix)
        assertTrue(updated.impastoRelief)
        assertFalse(updated.studioMirrorBw)
        assertEquals(ProportionGridMode.GOLDEN, updated.proportionGrid)
        assertEquals(HarmonyChoice.COMPLEMENTARY, updated.selectedHarmony)
    }
}
