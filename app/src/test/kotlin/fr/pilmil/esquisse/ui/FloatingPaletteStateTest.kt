package fr.pilmil.esquisse.ui

import fr.pilmil.esquisse.engine.EngineLayer
import fr.pilmil.esquisse.prefs.Handedness
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class FloatingPaletteStateTest {

    @Test
    fun resolveUsesHandednessDefaultWhenNoDockStored() {
        assertEquals(
            PanelDock(DockEdge.LEFT, 0.5f),
            FloatingPaletteDock.resolve(null, Handedness.RIGHT_HANDED),
        )
        assertEquals(
            PanelDock(DockEdge.RIGHT, 0.5f),
            FloatingPaletteDock.resolve(null, Handedness.LEFT_HANDED),
        )
        assertEquals(
            PanelDock(DockEdge.RIGHT, 0.5f),
            FloatingPaletteDock.resolve("INVALID", Handedness.LEFT_HANDED),
        )
    }

    @Test
    fun resolveKeepsPersistedDockAcrossRestarts() {
        val persisted = PanelDock(DockEdge.RIGHT, 0.32f).encode()
        assertEquals(
            PanelDock(DockEdge.RIGHT, 0.32f),
            FloatingPaletteDock.resolve(persisted, Handedness.RIGHT_HANDED),
        )
    }

    @Test
    fun flipSideSwapsLeftAndRightWhilePreservingHeightAndPersistingHandedness() {
        val fromLeft = FloatingPaletteDock.flipSide(
            PanelDock(DockEdge.LEFT, 0.25f),
            Handedness.RIGHT_HANDED,
        )
        assertEquals(PanelDock(DockEdge.RIGHT, 0.25f), fromLeft.dock)
        assertEquals(Handedness.LEFT_HANDED, fromLeft.handedness)

        val roundTrip = FloatingPaletteDock.flipSide(fromLeft.dock, fromLeft.handedness)
        assertEquals(PanelDock(DockEdge.LEFT, 0.25f), roundTrip.dock)
        assertEquals(Handedness.RIGHT_HANDED, roundTrip.handedness)
    }

    @Test
    fun flipSideFromHorizontalEdgeMovesToOppositeLateralSide() {
        val fromTopRightHanded = FloatingPaletteDock.flipSide(
            PanelDock(DockEdge.TOP, 0.8f),
            Handedness.RIGHT_HANDED,
        )
        assertEquals(PanelDock(DockEdge.RIGHT, 0.5f), fromTopRightHanded.dock)
        assertEquals(Handedness.LEFT_HANDED, fromTopRightHanded.handedness)

        val fromBottomLeftHanded = FloatingPaletteDock.flipSide(
            PanelDock(DockEdge.BOTTOM, 0.2f),
            Handedness.LEFT_HANDED,
        )
        assertEquals(PanelDock(DockEdge.LEFT, 0.5f), fromBottomLeftHanded.dock)
        assertEquals(Handedness.RIGHT_HANDED, fromBottomLeftHanded.handedness)
    }

    @Test
    fun handednessForEdgeMapsLateralEdgesOnly() {
        assertEquals(Handedness.RIGHT_HANDED, FloatingPaletteDock.handednessFor(DockEdge.LEFT))
        assertEquals(Handedness.LEFT_HANDED, FloatingPaletteDock.handednessFor(DockEdge.RIGHT))
        assertNull(FloatingPaletteDock.handednessFor(DockEdge.TOP))
        assertNull(FloatingPaletteDock.handednessFor(DockEdge.BOTTOM))
    }

    @Test
    fun toggleEraserAlternatesCleanly() {
        assertTrue(FloatingPaletteDock.toggleEraser(false))
        assertFalse(FloatingPaletteDock.toggleEraser(true))
    }

    @Test
    fun layerSummaryReflectsActiveLayerMaskAndLockState() {
        val layers = listOf(
            EngineLayer(id = 10, name = "Fond", opacity = 1f, blendMode = 0, visible = true, alphaLock = false, clip = false, hasMask = false),
            EngineLayer(id = 20, name = "Encrage", opacity = 1f, blendMode = 0, visible = true, alphaLock = false, clip = false, hasMask = true),
        )

        val normal = PaletteLayerSummary.fromLayers(layers, activeLayerId = 20, maskEditNodeId = 0, isLocked = false)
        assertTrue(normal.isVisible)
        assertEquals(2, normal.activeIndex1Based)
        assertEquals(2, normal.layerCount)
        assertEquals("Encrage", normal.activeName)
        assertEquals("2", normal.badgeText)
        assertFalse(normal.isMaskEditing)
        assertFalse(normal.isLocked)

        val maskEdit = PaletteLayerSummary.fromLayers(layers, activeLayerId = 20, maskEditNodeId = 20, isLocked = true)
        assertTrue(maskEdit.isMaskEditing)
        assertTrue(maskEdit.isLocked)
        assertEquals("M", maskEdit.badgeText)
        assertEquals("MSK", maskEdit.badgeTextFor("MSK"))

        val empty = PaletteLayerSummary.fromLayers(emptyList(), activeLayerId = -1, maskEditNodeId = 0, isLocked = false)
        assertFalse(empty.isVisible)
        assertEquals("", empty.badgeText)
        assertNull(empty.activeName)
    }

    @Test
    fun sliderAccessibilityMathClampsAndStepsSafely() {
        assertEquals(0f, SliderAccessibilityMath.coerceFraction(Float.NaN), 1e-6f)
        assertEquals(0f, SliderAccessibilityMath.coerceFraction(-0.5f), 1e-6f)
        assertEquals(1f, SliderAccessibilityMath.coerceFraction(1.4f), 1e-6f)
        assertEquals(0.6f, SliderAccessibilityMath.stepFraction(0.5f, +1), 1e-5f)
        assertEquals(0.4f, SliderAccessibilityMath.stepFraction(0.5f, -1), 1e-5f)
        assertEquals(1f, SliderAccessibilityMath.stepFraction(0.95f, +2), 1e-5f)
        assertEquals(0f, SliderAccessibilityMath.stepFraction(0.05f, -2), 1e-5f)
    }
}
