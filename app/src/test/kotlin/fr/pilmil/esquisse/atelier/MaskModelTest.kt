package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EngineNode
import fr.pilmil.esquisse.engine.EsquisseConstants
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class MaskModelTest {
    private fun layer(id: Int, mask: Boolean = false) = EngineNode(id, "Calque $id", hasMask = mask, maskEnabled = mask)

    private fun group(id: Int, mask: Boolean = false) =
        EngineNode(id, "Groupe $id", isGroup = true, depth = 1, hasMask = mask, maskEnabled = mask)

    @Test
    fun `appliquer un masque ne vaut que pour un calque qui en porte un`() {
        assertTrue(MaskModel.canApply(layer(1, mask = true)))
        assertFalse(MaskModel.canApply(layer(1)))
        assertFalse(MaskModel.canApply(group(2, mask = true)))
    }

    @Test
    fun `ajouter un masque est refuse quand il existe deja`() {
        assertTrue(MaskModel.canAdd(layer(1)))
        assertTrue(MaskModel.canAdd(group(2)))
        assertFalse(MaskModel.canAdd(layer(1, mask = true)))
    }

    @Test
    fun `la cible Pixels ne designe aucun masque`() {
        val nodes = listOf(layer(1, mask = true))
        assertEquals(0, MaskModel.editingNode(nodes, EsquisseConstants.TARGET_PIXELS, 1))
    }

    @Test
    fun `un groupe peut porter le masque edite sans etre calque actif`() {
        val nodes = listOf(group(10, mask = true), layer(1))
        assertEquals(10, MaskModel.editingNode(nodes, EsquisseConstants.TARGET_MASK, 10))
    }

    @Test
    fun `un porteur dont le masque a disparu n'est plus edite`() {
        val nodes = listOf(group(10), layer(1))
        assertEquals(0, MaskModel.editingNode(nodes, EsquisseConstants.TARGET_MASK, 10))
        assertEquals(0, MaskModel.editingNode(emptyList(), EsquisseConstants.TARGET_MASK, 7))
    }

    @Test
    fun `la miniature convertit les niveaux de gris en ARGB opaque`() {
        val gray = byteArrayOf(0, 127, -1, 64, 9, 9)
        val argb = MaskModel.thumbnailArgb(gray, 2, 2)
        assertArrayEquals(intArrayOf(0xFF000000.toInt(), 0xFF7F7F7F.toInt(), 0xFFFFFFFF.toInt(), 0xFF404040.toInt()), argb)
    }

    @Test
    fun `la miniature ne depasse jamais le tampon fourni`() {
        assertEquals(3, MaskModel.thumbnailArgb(byteArrayOf(1, 2, 3), 4, 4).size)
        assertEquals(0, MaskModel.thumbnailArgb(byteArrayOf(1, 2, 3), 0, 4).size)
    }
}
