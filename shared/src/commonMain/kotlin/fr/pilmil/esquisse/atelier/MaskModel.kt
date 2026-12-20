package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EngineNode
import fr.pilmil.esquisse.engine.EsquisseConstants

/** Règles pures de l'interface des masques de fusion 8 bits (évolution 19, §4 et §5.3). */
object MaskModel {
    /** Appliquer un masque cuit les pixels : calques seulement (`ES_ERR_UNSUPPORTED` sur un groupe). */
    fun canApply(node: EngineNode): Boolean = node.hasMask && !node.isGroup

    fun canAdd(node: EngineNode): Boolean = !node.hasMask

    fun editingNode(nodes: List<EngineNode>, target: Int, carrier: Int): Int {
        if (target != EsquisseConstants.TARGET_MASK) return 0
        return if (nodes.any { it.id == carrier && it.hasMask }) carrier else 0
    }

    /** Niveaux de gris (1 octet par pixel, 255 = révélé) vers des pixels ARGB opaques. */
    fun thumbnailArgb(gray: ByteArray, width: Int, height: Int): IntArray {
        val count = (width.toLong() * height).coerceIn(0L, gray.size.toLong()).toInt()
        val out = IntArray(count)
        for (i in 0 until count) {
            val level = gray[i].toInt() and 0xFF
            out[i] = (0xFF shl 24) or (level shl 16) or (level shl 8) or level
        }
        return out
    }
}
