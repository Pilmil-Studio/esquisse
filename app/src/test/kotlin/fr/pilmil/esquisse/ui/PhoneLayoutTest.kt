package fr.pilmil.esquisse.ui

import fr.pilmil.esquisse.ui.workspace.WorkspaceFormFactor
import fr.pilmil.esquisse.ui.workspace.workspaceFormFactor
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class PhoneLayoutTest {
    @Test
    fun telephoneEnPaysageResteEnInterfaceTelephone() {
        assertEquals(WorkspaceFormFactor.PHONE, workspaceFormFactor(851, 393))
        assertEquals(WorkspaceFormFactor.TABLET, workspaceFormFactor(960, 600))
        assertEquals(WorkspaceFormFactor.TABLET, workspaceFormFactor(600, 480))
    }

    @Test
    fun tabletLayoutStartsAt600Dp() {
        assertEquals(WorkspaceFormFactor.PHONE, workspaceFormFactor(599))
        assertEquals(WorkspaceFormFactor.TABLET, workspaceFormFactor(600))
    }

    @Test
    fun sheetStaysBetween40And55PercentOfTheScreen() {
        assertEquals(320, SheetLayout.heightDp(800, expanded = false))
        assertEquals(440, SheetLayout.heightDp(800, expanded = true))
    }

    @Test
    fun sheetDragStepsThroughHeightsThenCloses() {
        assertEquals(SheetDrag.NONE, SheetLayout.afterDrag(expanded = true, dragPx = 10f, thresholdPx = 24f))
        assertEquals(SheetDrag.REDUCE, SheetLayout.afterDrag(expanded = true, dragPx = 24f, thresholdPx = 24f))
        assertEquals(SheetDrag.CLOSE, SheetLayout.afterDrag(expanded = false, dragPx = 40f, thresholdPx = 24f))
        assertEquals(SheetDrag.EXPAND, SheetLayout.afterDrag(expanded = false, dragPx = -40f, thresholdPx = 24f))
        assertEquals(SheetDrag.NONE, SheetLayout.afterDrag(expanded = true, dragPx = -40f, thresholdPx = 24f))
    }

    @Test
    fun sizeDragIsBoundedAndStartsFromTheCurrentSize() {
        val start = BrushSizeScale.sizeToFraction(16f, 1f, 64f)
        assertEquals(16f, PhoneSizeDrag.size(start, 0f, 1f, 64f), 0.01f)
        assertEquals(64f, PhoneSizeDrag.size(start, 10_000f, 1f, 64f), 0.01f)
        assertEquals(1f, PhoneSizeDrag.size(start, -10_000f, 1f, 64f), 0.01f)
    }

    @Test
    fun selectionBarDropsColumnsOnNarrowScreensAndLargeFonts() {
        assertEquals(6, selectionBarColumns(800, 1f))
        assertTrue(selectionBarColumns(360, 1f) == 4)
        assertEquals(2, selectionBarColumns(320, 2f))
    }
}
