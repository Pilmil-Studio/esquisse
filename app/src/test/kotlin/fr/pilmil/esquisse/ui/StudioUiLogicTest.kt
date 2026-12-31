package fr.pilmil.esquisse.ui

import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.LayerEyeState
import fr.pilmil.esquisse.engine.CapacityProfile
import fr.pilmil.esquisse.engine.DeviceClass
import fr.pilmil.esquisse.engine.LiquifyMode
import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import fr.pilmil.esquisse.export.PdfImportError
import fr.pilmil.esquisse.prefs.QuickGesture
import fr.pilmil.esquisse.prefs.QuickMenuAction
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test
import java.util.Locale

class StudioUiLogicTest {
    @Test
    fun reconstructFallsBackToPushWithoutAReference() {
        val settings = LiquifySettings(mode = LiquifyMode.RECONSTRUCT, radiusPx = 90f)
        assertEquals(settings, settings.allowed(canReconstruct = true))
        assertEquals(settings.copy(mode = LiquifyMode.PUSH), settings.allowed(canReconstruct = false))
        val pinch = LiquifySettings(mode = LiquifyMode.PINCH)
        assertEquals(pinch, pinch.allowed(canReconstruct = false))
    }

    @Test
    fun theEyeTellsWhatHidesTheLayer() {
        assertEquals(R.string.layer_visible, layerEyeStateRes(LayerEyeState.VISIBLE, hiddenByGroup = false))
        assertEquals(R.string.ux_groupes_visible_group_hidden, layerEyeStateRes(LayerEyeState.VISIBLE, hiddenByGroup = true))
        assertEquals(R.string.layer_state_hidden, layerEyeStateRes(LayerEyeState.HIDDEN, hiddenByGroup = false))
        assertEquals(R.string.layer_state_hidden_twice, layerEyeStateRes(LayerEyeState.HIDDEN, hiddenByGroup = true))
        assertEquals(R.string.layer_visible_folder_hidden, layerEyeStateRes(LayerEyeState.VISIBLE_FOLDER_HIDDEN, hiddenByGroup = false))
    }

    @Test
    fun colorStepsWrapTheHueAndClampTheRest() {
        assertEquals(5f, ColorStep(0, hue = 15f).applyTo(350f, 0.5f, 0.5f).first, 0.001f)
        assertEquals(350f, ColorStep(0, hue = -15f).applyTo(5f, 0.5f, 0.5f).first, 0.001f)
        assertEquals(1f, ColorStep(0, saturation = 0.1f).applyTo(0f, 0.95f, 0.5f).second, 0.001f)
        assertEquals(0f, ColorStep(0, value = -0.1f).applyTo(0f, 0.5f, 0.05f).third, 0.001f)
        assertEquals("#0A0B0C", colorHex(0xFF0A0B0C.toInt()))
    }

    @Test
    fun settingsHeadersSummarizeTheState() {
        assertEquals(0, SettingsSummary.activeGestures(emptyMap()))
        val bindings = mapOf(
            QuickGesture.FOUR_FINGER_TAP to QuickMenuAction.UNDO,
            QuickGesture.SWIPE_FROM_BOTTOM to null,
        )
        assertEquals(1, SettingsSummary.activeGestures(bindings))
        assertEquals("9.3", SettingsSummary.palmMm(9.26f, Locale.US))
        assertEquals("9,3", SettingsSummary.palmMm(9.26f, Locale.FRENCH))
    }

    @Test
    fun hardwareSummaryReflectsClassAndBudget() {
        val budget = MemoryBudgetResult(200L * MemoryBudget.MIB, 48L * MemoryBudget.MIB, 2048, 2048)
        val pending = HardwareSummary.of(null, CapacityProfile.resolve(2L shl 30, null), budget)
        assertNull(pending.deviceClass)
        assertEquals(R.string.hardware_class_pending, deviceClassLabel(pending.deviceClass))
        assertEquals(200, pending.budgetMib)
        val capacity = CapacityProfile.resolve(6L shl 30, DeviceClass.STANDARD)
        val known = HardwareSummary.of(DeviceClass.STANDARD, capacity, budget)
        assertEquals(capacity.advisedLayers, known.advisedLayers)
        assertEquals(2048, known.canvasWidth)
    }

    @Test
    fun everyPdfErrorHasItsOwnMessage() {
        val messages = PdfImportError.entries.map(::pdfErrorMessage)
        assertEquals(messages.size, messages.toSet().size)
    }
}
