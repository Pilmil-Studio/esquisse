package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.VectorNodeData
import fr.pilmil.esquisse.engine.VectorPathData

/**
 * État immuable et opérations géométriques pures pour l'édition des chemins Bézier d'un calque vectoriel.
 * Les coordonnées sont en pixels de toile ; toute valeur non finie est écartée.
 */
data class VectorEditState(
    val active: Boolean = false,
    val layerId: Int = -1,
    val pathIndex: Int = -1,
    val originalPath: VectorPathData? = null,
    val workingPath: VectorPathData? = null,
    val selectedNodeIndex: Int = -1,
) {
    val dirty: Boolean
        get() = originalPath != null && workingPath != null && originalPath != workingPath

    companion object {
        const val MIN_STROKE_WIDTH = 0.5f
        const val MAX_STROKE_WIDTH = 512f
        const val MIN_NODE_COUNT_OPEN = 2
        const val MIN_NODE_COUNT_CLOSED = 3

        fun selectPath(layerId: Int, pathIndex: Int, path: VectorPathData): VectorEditState =
            VectorEditState(
                active = true,
                layerId = layerId,
                pathIndex = pathIndex,
                originalPath = path,
                workingPath = path,
                selectedNodeIndex = -1,
            )

        fun moveNode(path: VectorPathData, nodeIndex: Int, newX: Float, newY: Float): VectorPathData {
            if (nodeIndex !in path.nodes.indices || !newX.isFinite() || !newY.isFinite()) return path
            val n = path.nodes[nodeIndex]
            val dx = newX - n.x
            val dy = newY - n.y
            val updated = n.copy(
                x = newX,
                y = newY,
                inX = n.inX + dx,
                inY = n.inY + dy,
                outX = n.outX + dx,
                outY = n.outY + dy,
            )
            return path.copy(nodes = path.nodes.toMutableList().apply { set(nodeIndex, updated) })
        }

        fun moveInHandle(path: VectorPathData, nodeIndex: Int, newInX: Float, newInY: Float): VectorPathData {
            if (nodeIndex !in path.nodes.indices || !newInX.isFinite() || !newInY.isFinite()) return path
            val n = path.nodes[nodeIndex]
            val updated = n.copy(inX = newInX, inY = newInY)
            return path.copy(nodes = path.nodes.toMutableList().apply { set(nodeIndex, updated) })
        }

        fun moveOutHandle(path: VectorPathData, nodeIndex: Int, newOutX: Float, newOutY: Float): VectorPathData {
            if (nodeIndex !in path.nodes.indices || !newOutX.isFinite() || !newOutY.isFinite()) return path
            val n = path.nodes[nodeIndex]
            val updated = n.copy(outX = newOutX, outY = newOutY)
            return path.copy(nodes = path.nodes.toMutableList().apply { set(nodeIndex, updated) })
        }

        fun translatePath(path: VectorPathData, dx: Float, dy: Float): VectorPathData {
            if (!dx.isFinite() || !dy.isFinite()) return path
            return path.copy(
                nodes = path.nodes.map { n ->
                    n.copy(
                        x = n.x + dx,
                        y = n.y + dy,
                        inX = n.inX + dx,
                        inY = n.inY + dy,
                        outX = n.outX + dx,
                        outY = n.outY + dy,
                    )
                },
            )
        }

        fun toggleClosed(path: VectorPathData): VectorPathData {
            if (!path.closed && path.nodes.size < MIN_NODE_COUNT_CLOSED) return path
            return path.copy(closed = !path.closed)
        }

        fun setStrokeWidth(path: VectorPathData, width: Float): VectorPathData {
            if (!width.isFinite()) return path
            val clamped = width.coerceIn(MIN_STROKE_WIDTH, MAX_STROKE_WIDTH)
            val oldWidth = path.strokeWidth.coerceAtLeast(MIN_STROKE_WIDTH)
            val scale = clamped / oldWidth
            val nodes = if (path.variableWidth) {
                path.nodes.map { it.copy(width = (it.width * scale).coerceIn(MIN_STROKE_WIDTH, MAX_STROKE_WIDTH)) }
            } else {
                path.nodes
            }
            return path.copy(strokeWidth = clamped, nodes = nodes)
        }

        fun setStrokeColor(path: VectorPathData, argb: Int): VectorPathData = path.copy(strokeArgb = argb)

        fun setFillColor(path: VectorPathData, argb: Int): VectorPathData = path.copy(fillArgb = argb)

        fun toggleFill(path: VectorPathData, colorArgb: Int): VectorPathData =
            if (path.fillArgb != 0) path.copy(fillArgb = 0) else path.copy(fillArgb = colorArgb or 0xFF000000.toInt())

        fun removeNode(path: VectorPathData, nodeIndex: Int): VectorPathData {
            if (nodeIndex !in path.nodes.indices) return path
            val minKeep = if (path.closed) MIN_NODE_COUNT_CLOSED else MIN_NODE_COUNT_OPEN
            if (path.nodes.size <= minKeep) return path
            return path.copy(nodes = path.nodes.filterIndexed { i, _ -> i != nodeIndex })
        }

        fun isAnchorValid(node: VectorNodeData): Boolean =
            node.x.isFinite() && node.y.isFinite() &&
                node.inX.isFinite() && node.inY.isFinite() &&
                node.outX.isFinite() && node.outY.isFinite() &&
                node.width.isFinite()
    }
}
