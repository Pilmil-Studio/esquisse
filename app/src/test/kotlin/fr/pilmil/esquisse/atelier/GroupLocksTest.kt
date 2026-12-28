package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EngineNode
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class GroupLocksTest {
    private fun layer(id: Int, parent: Int = 0) = EngineNode(id, "Calque $id", parentId = parent)

    private fun group(id: Int, parent: Int = 0) = EngineNode(id, "Groupe $id", parentId = parent, isGroup = true)

    // 1 à la racine ; groupe 10 > (2, groupe 11 > 3) ; 4 à la racine.
    private val tree = listOf(layer(1), layer(2, 10), layer(3, 11), group(11, 10), group(10), layer(4))

    @Test
    fun groupLockReachesEveryDescendant() {
        val locked = setOf(10)
        listOf(10, 2, 11, 3).forEach { assertTrue(GroupLocks.isLocked(tree, locked, it)) }
        listOf(1, 4).forEach { assertFalse(GroupLocks.isLocked(tree, locked, it)) }
    }

    @Test
    fun strokesFollowTheMaskBeingEdited() {
        // Calque 4 verrouillé et actif, masque du groupe 10 (libre) en édition : le trait va dans le masque.
        assertFalse(GroupLocks.strokeRefused(tree, setOf(4), 4, 10))
        assertTrue(GroupLocks.strokeRefused(tree, setOf(10), 4, 10))
        assertTrue(GroupLocks.strokeRefused(tree, setOf(4), 4, 0))
        assertFalse(GroupLocks.strokeRefused(tree, setOf(10), 4, 0))
    }

    @Test
    fun childLockIsKeptApartFromTheGroupLock() {
        assertTrue(GroupLocks.inherited(tree, setOf(10), 3))
        assertFalse(GroupLocks.inherited(tree, setOf(3), 3))
        assertFalse(GroupLocks.inherited(tree, setOf(10), 10))
        assertFalse(GroupLocks.inLockedGroup(tree, setOf(3), 3))
        assertTrue(GroupLocks.inLockedGroup(tree, setOf(10), 10))
    }

    @Test
    fun structureOfALockedGroupIsProtectedFromOutsideAndInside() {
        val inner = setOf(11)
        // Supprimer ou aplatir le groupe parent emporterait le groupe verrouillé.
        assertTrue(GroupLocks.protectsStructure(tree, inner, 10))
        assertTrue(GroupLocks.protectsStructure(tree, inner, 11))
        assertTrue(GroupLocks.protectsStructure(tree, inner, 3))
        assertFalse(GroupLocks.protectsStructure(tree, inner, 2))
        assertFalse(GroupLocks.protectsStructure(tree, inner, 4))
        // Un calque verrouillé seul reste déplaçable, comme avant.
        assertFalse(GroupLocks.protectsStructure(tree, setOf(2), 2))
    }
}
