package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EngineNode
import fr.pilmil.esquisse.engine.EsquisseConstants
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

class MaskModelTest {
    @Test
    fun addAndApplyRulesForLayersAndGroups() {
        val layerNoMask = EngineNode(id = 1, name = "Calque", isGroup = false, hasMask = false)
        val layerWithMask = EngineNode(id = 2, name = "Masqué", isGroup = false, hasMask = true)
        val groupWithMask = EngineNode(id = 3, name = "Groupe", isGroup = true, hasMask = true)

        assertTrue(MaskModel.canAdd(layerNoMask))
        assertFalse(MaskModel.canAdd(layerWithMask))
        assertTrue(MaskModel.canApply(layerWithMask))
        assertFalse(MaskModel.canApply(groupWithMask))

        val nodes = listOf(layerNoMask, layerWithMask, groupWithMask)
        assertEquals(0, MaskModel.editingNode(nodes, EsquisseConstants.TARGET_PIXELS, carrier = 2))
        assertEquals(2, MaskModel.editingNode(nodes, EsquisseConstants.TARGET_MASK, carrier = 2))
        assertEquals(0, MaskModel.editingNode(nodes, EsquisseConstants.TARGET_MASK, carrier = 1))
    }

    @Test
    fun thumbnailArgbConvertsGrayscaleBytes() {
        val argb = MaskModel.thumbnailArgb(byteArrayOf(0, 128.toByte(), 255.toByte()), 3, 1)
        assertEquals(3, argb.size)
        assertEquals(0xFF000000.toInt(), argb[0])
        assertEquals(0xFF808080.toInt(), argb[1])
        assertEquals(0xFFFFFFFF.toInt(), argb[2])
    }
}
