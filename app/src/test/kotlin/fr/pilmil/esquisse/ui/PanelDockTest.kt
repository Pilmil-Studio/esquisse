package fr.pilmil.esquisse.ui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class PanelDockTest {
    @Test
    fun snapsToNearestEdgeKeepingPositionAlongIt() {
        assertEquals(PanelDock(DockEdge.LEFT, 0.25f), PanelDock.nearest(50f, 250f, 1000f, 1000f))
        assertEquals(PanelDock(DockEdge.RIGHT, 0.8f), PanelDock.nearest(980f, 800f, 1000f, 1000f))
        assertEquals(PanelDock(DockEdge.TOP, 0.4f), PanelDock.nearest(400f, 30f, 1000f, 1000f))
        assertEquals(PanelDock(DockEdge.BOTTOM, 0.6f), PanelDock.nearest(600f, 990f, 1000f, 1000f))
    }

    @Test
    fun encodesAndDecodes() {
        val d = PanelDock(DockEdge.BOTTOM, 0.333f)
        assertEquals(d, PanelDock.decode(d.encode()))
        assertEquals(PanelDock(DockEdge.LEFT, 0.5f), PanelDock.decode("LEFT:abc"))
        assertNull(PanelDock.decode("NOWHERE:0.2"))
        assertNull(PanelDock.decode(null))
        assertEquals(true, PanelDock(DockEdge.TOP, 0f).horizontal)
        assertEquals(false, PanelDock(DockEdge.LEFT, 0.5f).horizontal)
    }
}
