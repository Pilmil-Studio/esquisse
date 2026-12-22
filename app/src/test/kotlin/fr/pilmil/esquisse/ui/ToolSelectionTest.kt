package fr.pilmil.esquisse.ui

import org.junit.Assert.assertEquals
import org.junit.Test

class ToolSelectionTest {
    @Test
    fun switchingEitherWayLeavesCanvasClearFromEveryPanel() {
        for (panel in ActivePopover.entries) {
            assertEquals(ToolSelection(false, ActivePopover.NONE), ToolSelection(true, panel).tap(false))
            assertEquals(ToolSelection(true, ActivePopover.NONE), ToolSelection(false, panel).tap(true))
        }
    }

    @Test
    fun tappingActiveToolTogglesOnlyItsOwnOptions() {
        for (panel in ActivePopover.entries) {
            val brush = if (panel == ActivePopover.BRUSHES) ActivePopover.NONE else ActivePopover.BRUSHES
            val eraser = if (panel == ActivePopover.ERASER) ActivePopover.NONE else ActivePopover.ERASER
            assertEquals(ToolSelection(false, brush), ToolSelection(false, panel).tap(false))
            assertEquals(ToolSelection(true, eraser), ToolSelection(true, panel).tap(true))
        }
    }
}
