package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EngineNode
import fr.pilmil.esquisse.engine.EsquisseConstants
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class LayerTreeModelTest {
    private fun layer(id: Int, parent: Int = 0, depth: Int = 0, clip: Boolean = false) =
        EngineNode(id, "Calque $id", parentId = parent, depth = depth, clip = clip)

    private fun group(id: Int, parent: Int = 0, depth: Int = 1, expanded: Boolean = true) = EngineNode(
        id,
        "Groupe $id",
        isGroup = true,
        parentId = parent,
        depth = depth,
        expanded = expanded,
        blendMode = EsquisseConstants.BLEND_PASS_THROUGH,
    )

    /** Ordre plat du moteur, du bas vers le haut : 1, [10 : 2, [11 : 3], 4], 5. */
    private val tree = listOf(
        layer(1),
        group(10),
        layer(2, 10, 1),
        group(11, 10, 2),
        layer(3, 11, 2),
        layer(4, 10, 1),
        layer(5),
    )

    private val flat = listOf(layer(1), layer(2), layer(3))

    private fun ids(rows: List<LayerTreeRow>) = rows.map { it.node.id }

    private fun change(nodes: List<EngineNode>, id: Int, edit: (EngineNode) -> EngineNode) =
        nodes.map { if (it.id == id) edit(it) else it }

    @Test
    fun rowsShowGroupHeaderAboveItsChildren() {
        val rows = LayerListModel.visibleRows(tree)
        assertEquals(listOf(5, 10, 4, 11, 3, 2, 1), ids(rows))
        assertEquals(listOf(0, 0, 1, 1, 2, 1, 0), rows.map { it.nesting })
        assertEquals(3, rows[4].level)
        assertEquals("Groupe 11", rows[4].parentName)
        assertNull(rows[0].parentName)
    }

    @Test
    fun flatDocumentKeepsTheReversedList() {
        assertEquals(listOf(3, 2, 1), ids(LayerListModel.visibleRows(flat)))
    }

    @Test
    fun collapsedGroupHidesItsDescendants() {
        val outer = change(tree, 10) { it.copy(expanded = false) }
        assertEquals(listOf(5, 10, 1), ids(LayerListModel.visibleRows(outer)))
        val inner = change(tree, 11) { it.copy(expanded = false) }
        assertEquals(listOf(5, 10, 4, 11, 2, 1), ids(LayerListModel.visibleRows(inner)))
        assertEquals(7, LayerListModel.visibleRows(outer, expandAll = true).size)
    }

    @Test
    fun draggedGroupHidesItsChildren() {
        assertEquals(listOf(5, 10, 1), ids(LayerListModel.visibleRows(tree, hiddenChildrenOf = 10)))
    }

    @Test
    fun collapsedGroupSignalsTheActiveLayerItHides() {
        val collapsed = change(tree, 10) { it.copy(expanded = false) }
        assertTrue(LayerListModel.hidesActive(collapsed, collapsed[1], 3))
        assertFalse(LayerListModel.hidesActive(collapsed, collapsed[1], 5))
        assertFalse(LayerListModel.hidesActive(tree, tree[1], 3))
    }

    @Test
    fun hiddenGroupDimsItsWholeSubtree() {
        val hidden = change(tree, 10) { it.copy(visible = false) }
        val rows = LayerListModel.visibleRows(hidden).associateBy { it.node.id }
        assertFalse(rows.getValue(10).hiddenByAncestor)
        assertFalse(rows.getValue(10).effectiveVisible)
        listOf(2, 3, 4, 11).forEach {
            assertTrue(rows.getValue(it).hiddenByAncestor)
            assertFalse(rows.getValue(it).effectiveVisible)
        }
        assertTrue(rows.getValue(5).effectiveVisible)
    }

    @Test
    fun indentationIsCappedAtFourLevels() {
        assertEquals(0, LayerListModel.indentDp(0))
        assertEquals(16, LayerListModel.indentDp(1))
        assertEquals(64, LayerListModel.indentDp(4))
        assertEquals(64, LayerListModel.indentDp(9))
    }

    @Test
    fun groupCreationRespectsTheDepthLimit() {
        assertTrue(LayerListModel.canAddGroup(tree, 0, 1))
        assertTrue(LayerListModel.canAddGroup(tree, 11, 3))
        assertFalse(LayerListModel.canAddGroup(tree, 11, 2))
        assertTrue(LayerListModel.canWrap(tree, 10, 3))
        assertFalse(LayerListModel.canWrap(tree, 10, 2))
        assertTrue(LayerListModel.canWrap(tree, 3, 3))
    }

    @Test
    fun reparentRefusesCyclesLayersAsParentsAndExcessDepth() {
        assertFalse(LayerListModel.canReparent(tree, 10, 11, 8))
        assertFalse(LayerListModel.canReparent(tree, 10, 10, 8))
        assertFalse(LayerListModel.canReparent(tree, 2, 5, 8))
        // Un calque n'ajoute pas de niveau.
        assertTrue(LayerListModel.canReparent(tree, 5, 11, 2))
        val withEmpty = tree + group(12)
        assertFalse(LayerListModel.canReparent(withEmpty, 10, 12, 2))
        assertTrue(LayerListModel.canReparent(withEmpty, 10, 12, 3))
        // Document déjà trop profond : réorganisable tant qu'il ne s'approfondit pas.
        assertTrue(LayerListModel.canReparent(tree, 11, 0, 1))
    }

    @Test
    fun moveIntoListsOtherValidGroups() {
        assertEquals(listOf(10, 11), LayerListModel.moveIntoTargets(tree, 1, 4).map { it.id })
        assertEquals(listOf(11), LayerListModel.moveIntoTargets(tree, 2, 4).map { it.id })
        assertTrue(LayerListModel.moveIntoTargets(tree + group(12), 10, 2).isEmpty())
    }

    @Test
    fun moveOutPlacesTheNodeJustAboveItsFormerGroup() {
        val spot = LayerListModel.moveOutSpot(tree, 3)
        assertEquals(NodeSpot(10, 2), spot)
        val moved = LayerListModel.applyMove(tree, 3, spot!!)
        assertEquals(listOf(1, 10, 2, 11, 3, 4, 5), moved.map { it.id })
        assertEquals(10, LayerListModel.find(moved, 3)?.parentId)
        assertEquals(1, LayerListModel.find(moved, 3)?.depth)
        assertNull(LayerListModel.moveOutSpot(tree, 1))
    }

    @Test
    fun movingAGroupCarriesItsSubtreeAndUpdatesDepths() {
        val moved = LayerListModel.applyMove(tree + group(12), 10, NodeSpot(12, 0))
        assertEquals(listOf(1, 5, 12, 10, 2, 11, 3, 4), moved.map { it.id })
        assertEquals(2, LayerListModel.find(moved, 10)?.depth)
        assertEquals(3, LayerListModel.find(moved, 11)?.depth)
        assertEquals(3, LayerListModel.find(moved, 3)?.depth)
    }

    @Test
    fun stepsStayAmongSiblings() {
        assertEquals(NodeSpot(10, 1), LayerListModel.stepSpot(tree, 2, up = true))
        assertNull(LayerListModel.stepSpot(tree, 2, up = false))
        assertNull(LayerListModel.stepSpot(tree, 4, up = true))
        assertEquals(NodeSpot(0, 0), LayerListModel.stepSpot(tree, 10, up = false))
    }

    @Test
    fun newLayerGoesAboveTheActiveOneInItsGroup() {
        assertEquals(LayerInsertion(2, NodeSpot(11, 1)), LayerListModel.insertionAbove(tree, 3))
        assertEquals(LayerInsertion(1, NodeSpot(0, 1)), LayerListModel.insertionAbove(tree, 1))
        assertEquals(LayerInsertion(3, NodeSpot(0, 3)), LayerListModel.insertionAbove(tree, -1))
        assertEquals(LayerListModel.insertAbove(1, flat.size), LayerListModel.insertionAbove(flat, 2).rootIndex)
    }

    @Test
    fun dropOnAFlatListMatchesThePreviousBehaviour() {
        val rows = LayerListModel.visibleRows(flat)
        assertNull(LayerListModel.dropTarget(flat, rows, 0, 0.3f, 4))
        val target = LayerListModel.dropTarget(flat, rows, 0, 0.6f, 4)
        assertEquals(NodeSpot(0, LayerListModel.moveTarget(3, 0, 1)), target?.spot)
        assertEquals(NodeSpot(0, 2), LayerListModel.dropTarget(flat, rows, 2, -9f, 4)?.spot)
    }

    @Test
    fun dropOnGroupCenterPutsInsideAndEdgesPutBeside() {
        val rows = LayerListModel.visibleRows(tree)
        val into = LayerListModel.dropTarget(tree, rows, 6, -5f, 4)
        assertEquals(DropTarget(NodeSpot(10, 3), 10, into = true, valid = true), into)
        val above = LayerListModel.dropTarget(tree, rows, 6, -5.4f, 4)
        assertEquals(DropTarget(NodeSpot(0, 1), 10, into = false, valid = true), above)
        // Juste sous l'en-tête d'un groupe déplié : on est dans le groupe.
        assertEquals(into, LayerListModel.dropTarget(tree, rows, 6, -4.6f, 4))
    }

    @Test
    fun dropAtTheEdgeOfAnOuterRowLeavesTheGroup() {
        val rows = LayerListModel.visibleRows(tree)
        val target = LayerListModel.dropTarget(tree, rows, 5, 0.6f, 4)
        assertEquals(NodeSpot(0, 1), target?.spot)
    }

    @Test
    fun dropBeyondTheDepthLimitIsMarkedInvalid() {
        val nodes = tree + group(12)
        val rows = LayerListModel.visibleRows(nodes, hiddenChildrenOf = 12)
        val target = LayerListModel.dropTarget(nodes, rows, 0, 4f, 2)
        assertEquals(11, target?.rowId)
        assertEquals(false, target?.valid)
        assertEquals(true, LayerListModel.dropTarget(nodes, rows, 0, 4f, 3)?.valid)
    }

    @Test
    fun removingAGroupMovesTheActiveLayerOutside() {
        assertEquals(1, LayerListModel.activeAfterSubtreeRemove(tree, 3, 10))
        assertEquals(5, LayerListModel.activeAfterSubtreeRemove(tree, 5, 10))
        // Calque du bas : rien dessous, on prend le premier calque au-dessus.
        assertEquals(2, LayerListModel.activeAfterSubtreeRemove(tree, 1, 1))
        assertTrue(LayerListModel.canRemoveSubtree(tree, 10))
        assertFalse(LayerListModel.canRemoveSubtree(listOf(group(10), layer(1, 10, 1)), 10))
    }

    @Test
    fun mergeDownNeedsASiblingLayerBelow() {
        assertTrue(LayerListModel.canMergeDown(flat, 2))
        assertEquals(1, LayerListModel.mergeDownTarget(flat, 2)?.id)
        assertFalse(LayerListModel.mergeDownBakesMasks(flat, 2))
        assertFalse(LayerListModel.canMergeDown(flat, 1))
        assertNull(LayerListModel.mergeDownTarget(flat, 1))
        assertFalse(LayerListModel.canMergeDown(tree, 4))
        assertFalse(LayerListModel.canMergeDown(tree, 2))
        assertFalse(LayerListModel.canMergeDown(tree, 10))
        assertNull(LayerListModel.mergeDownTarget(tree, 10))
    }

    @Test
    fun mergeDownSupportsMaskedLayersAndSignalsBaking() {
        val maskedBelow = change(flat, 1) { it.copy(hasMask = true, maskEnabled = true) }
        val maskedAbove = change(flat, 2) { it.copy(hasMask = true, maskEnabled = true) }
        val maskedBoth = change(maskedBelow, 2) { it.copy(hasMask = true, maskEnabled = false) }
        assertTrue(LayerListModel.canMergeDown(maskedBelow, 2))
        assertTrue(LayerListModel.mergeDownBakesMasks(maskedBelow, 2))
        assertTrue(LayerListModel.canMergeDown(maskedAbove, 2))
        assertTrue(LayerListModel.mergeDownBakesMasks(maskedAbove, 2))
        assertTrue(LayerListModel.canMergeDown(maskedBoth, 2))
        assertTrue(LayerListModel.mergeDownBakesMasks(maskedBoth, 2))
        assertFalse(LayerListModel.mergeDownBakesMasks(maskedBelow, 1))
        val maskedGroup = change(tree, 11) { it.copy(hasMask = true) }
        assertFalse(LayerListModel.canMergeDown(maskedGroup, 4))
        assertFalse(LayerListModel.mergeDownBakesMasks(maskedGroup, 4))
    }

    @Test
    fun clippingIsBlockedAboveAPassThroughGroup() {
        assertTrue(LayerListModel.clipBlockedByPassThrough(tree, 4))
        assertTrue(LayerListModel.clipBlockedByPassThrough(tree, 5))
        assertFalse(LayerListModel.clipBlockedByPassThrough(tree, 2))
        val isolated = change(tree, 11) { it.copy(blendMode = EsquisseConstants.BLEND_NORMAL) }
        assertFalse(LayerListModel.clipBlockedByPassThrough(isolated, 4))
    }

    @Test
    fun confirmationsAreAskedOnlyWhenSomethingCanBeLost() {
        val passThrough = group(10)
        assertFalse(LayerListModel.ungroupLosesSettings(passThrough))
        assertTrue(LayerListModel.ungroupLosesSettings(passThrough.copy(opacity = 0.5f)))
        assertTrue(LayerListModel.ungroupLosesSettings(passThrough.copy(blendMode = EsquisseConstants.BLEND_MULTIPLY)))
        assertFalse(LayerListModel.ungroupLosesSettings(passThrough.copy(blendMode = EsquisseConstants.BLEND_NORMAL)))
        assertFalse(LayerListModel.flattenMayChangeLook(tree, passThrough))
        val multiply = change(tree, 3) { it.copy(blendMode = EsquisseConstants.BLEND_MULTIPLY) }
        assertTrue(LayerListModel.flattenMayChangeLook(multiply, passThrough))
        val isolated = passThrough.copy(blendMode = EsquisseConstants.BLEND_NORMAL)
        assertFalse(LayerListModel.flattenMayChangeLook(multiply, isolated))
    }

    @Test
    fun folderCompositeNeedsAdjacentSiblings() {
        assertTrue(LayerListModel.adjacentSiblings(flat, setOf(1, 2)))
        assertFalse(LayerListModel.adjacentSiblings(flat, setOf(1, 3)))
        assertFalse(LayerListModel.adjacentSiblings(tree, setOf(2, 4)))
    }

    @Test
    fun newGroupTakesTheFirstFreeName() {
        val named = flat + group(10).copy(name = "Groupe 1")
        assertEquals("Groupe 2", LayerListModel.nextGroupName(named) { "Groupe $it" })
    }

    @Test
    fun layerBlendModesAreSeventeenInFamilies() {
        val families = BlendModeFamilies.forNode(isGroup = false)
        assertEquals(
            listOf(
                BlendFamily.NORMAL,
                BlendFamily.DARKEN,
                BlendFamily.LIGHTEN,
                BlendFamily.CONTRAST,
                BlendFamily.COMPARISON,
                BlendFamily.COLOR,
            ),
            families.map { it.first },
        )
        val modes = families.flatMap { it.second }
        assertEquals(17, modes.size)
        assertEquals((EsquisseConstants.BLEND_NORMAL..EsquisseConstants.BLEND_LUMINOSITY).toSet(), modes.toSet())
    }

    @Test
    fun onlyGroupsOfferPassThrough() {
        val groupModes = BlendModeFamilies.forNode(isGroup = true).flatMap { it.second }
        assertEquals(EsquisseConstants.BLEND_PASS_THROUGH, groupModes.first())
        assertEquals(18, groupModes.size)
        val layerModes = BlendModeFamilies.forNode(isGroup = false).flatMap { it.second }
        assertFalse(EsquisseConstants.BLEND_PASS_THROUGH in layerModes)
    }
}
