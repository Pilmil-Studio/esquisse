package fr.pilmil.esquisse.ui

import org.junit.Assert.assertEquals
import org.junit.Test

class ChromeFadeTest {
    @Test
    fun barresEffaceesPendantLeTraitPleinesSinon() {
        assertEquals(0f, chromeTargetAlpha(true), 0f)
        assertEquals(1f, chromeTargetAlpha(false), 0f)
    }

    @Test
    fun alphaInitialPlein() {
        assertEquals(1f, ChromeFade().alpha.value, 0f)
    }
}
