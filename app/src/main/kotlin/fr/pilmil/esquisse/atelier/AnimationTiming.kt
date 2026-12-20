package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EngineNode

internal object AnimationTiming {
    const val MAX_HOLD = 120

    fun readHolds(raw: Any?): Map<Int, Int> = buildMap {
        (raw as? Map<*, *>)?.forEach { (key, value) ->
            val id = (key as? String)?.toIntOrNull()
            val ticks = (value as? Number)?.toDouble()
            if (id != null && id in 1..0xFFFE && ticks != null && ticks in 2.0..MAX_HOLD.toDouble() &&
                ticks == ticks.toInt().toDouble()
            ) {
                put(id, ticks.toInt())
            }
        }
    }

    fun elapsedMs(ticks: Long, fps: Int): Long = (ticks * 1000 + fps / 2) / fps

    fun frames(nodes: List<EngineNode>, background: Int): List<EngineNode> =
        nodes.filter { it.parentId == 0 && it.id != background && drawingLayer(nodes, it.id, -1) != null }

    fun drawingLayer(nodes: List<EngineNode>, frame: Int, activeLayer: Int): Int? {
        val frameNode = LayerListModel.find(nodes, frame) ?: return null
        if (!frameNode.isGroup) return frame
        val subtree = LayerListModel.subtreeIds(nodes, frame)
        val leaves = nodes.filter { !it.isGroup && it.id in subtree }
        return leaves.firstOrNull { it.id == activeLayer }?.id
            ?: leaves.lastOrNull { it.visible }?.id
            ?: leaves.lastOrNull()?.id
    }

    class Schedule(private val holds: List<Int>) {
        val totalTicks: Int = holds.sum()
        private var index = 0
        private var tick = 0

        fun nextIndex(): Int? {
            val hold = holds.getOrNull(index) ?: return null
            val current = index
            tick++
            if (tick >= hold) {
                tick = 0
                index++
            }
            return current
        }
    }
}
