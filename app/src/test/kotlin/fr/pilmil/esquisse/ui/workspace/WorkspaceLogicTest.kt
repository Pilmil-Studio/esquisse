package fr.pilmil.esquisse.ui.workspace

import fr.pilmil.esquisse.prefs.Handedness
import fr.pilmil.esquisse.prefs.PanelSide
import fr.pilmil.esquisse.prefs.PinnedPanel
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class WorkspaceLogicTest {
    @Test
    fun formFactorFollowsWidth() {
        assertEquals(WorkspaceFormFactor.PHONE, workspaceFormFactor(411))
        assertEquals(WorkspaceFormFactor.PHONE, workspaceFormFactor(599))
        assertEquals(WorkspaceFormFactor.TABLET, workspaceFormFactor(600))
        assertEquals(WorkspaceFormFactor.TABLET, workspaceFormFactor(800))
    }

    @Test
    fun hostNotComposedWhenOff() {
        assertFalse(shouldComposeWorkspaceHost(enabled = false, freeSketch = false))
        assertFalse(shouldComposeWorkspaceHost(enabled = false, freeSketch = true))
        assertFalse(shouldComposeWorkspaceHost(enabled = true, freeSketch = true))
        assertTrue(shouldComposeWorkspaceHost(enabled = true, freeSketch = false))
    }

    @Test
    fun sideDefaultsFollowHandednessAndOverrideWins() {
        assertEquals(PanelSide.RIGHT, resolvePanelSide(null, Handedness.RIGHT_HANDED))
        assertEquals(PanelSide.LEFT, resolvePanelSide(null, Handedness.LEFT_HANDED))
        assertEquals(PanelSide.LEFT, resolvePanelSide(PanelSide.LEFT, Handedness.RIGHT_HANDED))
        assertEquals(PanelSide.LEFT, PanelSide.RIGHT.opposite())
    }

    @Test
    fun trialCountsAccumulateAndReset() {
        var c = TrialCounts()
        c = c.opened(PinnedPanel.BRUSHES).opened(PinnedPanel.COLOR).opened(PinnedPanel.COLOR).switched().favoriteUsed()
        assertEquals(3, c.panelOpens)
        assertEquals(2, c.colorOpens)
        assertEquals(1, c.switches)
        assertEquals(1, c.favoriteUses)
        WorkspaceTrial.opened(PinnedPanel.LAYERS)
        assertEquals(1, WorkspaceTrial.counts.layerOpens)
        WorkspaceTrial.reset()
        assertEquals(TrialCounts(), WorkspaceTrial.counts)
    }
}
