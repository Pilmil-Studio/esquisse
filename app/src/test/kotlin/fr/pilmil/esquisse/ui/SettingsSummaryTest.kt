package fr.pilmil.esquisse.ui

import fr.pilmil.esquisse.prefs.QuickGesture
import fr.pilmil.esquisse.prefs.QuickMenuAction
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.Locale

class SettingsSummaryTest {
    @Test
    fun palmMmUsesLocalizedDecimalSeparator() {
        assertEquals("18,5", SettingsSummary.palmMm(18.46f, Locale.FRENCH))
        assertEquals("12,0", SettingsSummary.palmMm(12.0f, Locale.GERMAN))
        assertEquals("18.5", SettingsSummary.palmMm(18.46f, Locale.US))
    }

    @Test
    fun stylusSectionShowsToggleAndRoundedPalmThreshold() {
        assertEquals("Activé · 18,5 mm", SettingsSummary.stylusSection(true, "18,5 mm", "Activé", "Désactivé"))
        assertEquals("Désactivé · 12,0 mm", SettingsSummary.stylusSection(false, "12,0 mm", "Activé", "Désactivé"))
    }

    @Test
    fun gesturesAidsSectionCountsActiveBindings() {
        val bindings = mapOf(
            QuickGesture.FOUR_FINGER_TAP to QuickMenuAction.QUICK_MENU,
            QuickGesture.THREE_FINGER_SWIPE_DOWN to null,
        )
        assertEquals(1, SettingsSummary.activeGestures(bindings))
        val summary = SettingsSummary.gesturesAidsSection("10 dp", true, bindings, "Activé", "Désactivé")
        assertTrue(summary.contains("10 dp"))
        assertTrue(summary.contains("Activé"))
        assertTrue(summary.contains("1/${QuickGesture.entries.size}"))
    }

    @Test
    fun interfaceSectionCombinesHandAndDeviceLabel() {
        assertEquals("Droitier · Standard", SettingsSummary.interfaceSection("Droitier", "Standard"))
    }
}
