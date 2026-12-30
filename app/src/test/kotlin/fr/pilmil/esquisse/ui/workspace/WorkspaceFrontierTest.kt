package fr.pilmil.esquisse.ui.workspace

import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import fr.pilmil.esquisse.atelier.WorkspaceFeature
import fr.pilmil.esquisse.atelier.WorkspaceMode
import fr.pilmil.esquisse.ui.ToolEntry
import fr.pilmil.esquisse.ui.ToolSection
import fr.pilmil.esquisse.ui.availableIn
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class WorkspaceFrontierTest {
    @Test
    fun theSketchbookKeepsEveryToolOfItsMenu() {
        WorkspaceTool.entries.forEach { tool ->
            assertTrue("$tool a disparu du Carnet", tool.availableIn(WorkspaceMode.CARNET))
            assertTrue("$tool a disparu de l'Atelier", tool.availableIn(WorkspaceMode.ATELIER))
        }
    }

    @Test
    fun toolsFollowTheSharedFrontier() {
        WorkspaceTool.entries.forEach { tool ->
            val feature = tool.feature ?: return@forEach
            WorkspaceMode.entries.forEach { mode -> assertEquals(feature.availableIn(mode), tool.availableIn(mode)) }
        }
    }

    @Test
    fun layersAndCanvasFormatBelongToTheStudio() {
        assertEquals(AtelierTab.entries, AtelierTab.visibleIn(WorkspaceMode.ATELIER))
        val carnet = AtelierTab.visibleIn(WorkspaceMode.CARNET)
        assertFalse(AtelierTab.LAYERS in carnet)
        assertFalse(AtelierTab.CANVAS in carnet)
        assertFalse(AtelierTab.FILES in carnet)
        assertFalse(WorkspaceFeature.EXTENDED_BRUSHES.availableIn(WorkspaceMode.CARNET))
        assertEquals(WorkspaceFeature.SELECTION_AND_LASSO, WorkspaceTool.LASSO_FILL.feature)
        assertEquals(WorkspaceFeature.SELECTION_AND_LASSO, WorkspaceTool.LASSO_ERASE.feature)
    }

    @Test
    fun menuSectionsKeepTheirToolsInOrder() {
        val sections = listOf(
            ToolSection(1, listOf(entry(WorkspaceTool.SELECTION), entry(WorkspaceTool.LIQUIFY))),
            ToolSection(2, emptyList()),
        )
        val shown = sections.availableIn(WorkspaceMode.CARNET)
        assertEquals(1, shown.size)
        assertEquals(listOf(WorkspaceTool.SELECTION, WorkspaceTool.LIQUIFY), shown.single().tools.map { it.tool })
    }

    private fun entry(tool: WorkspaceTool) = ToolEntry(tool, Icons.Default.Add, 0, false) {}
}
