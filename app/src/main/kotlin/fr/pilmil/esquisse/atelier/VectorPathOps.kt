package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.VectorNodeData
import fr.pilmil.esquisse.engine.VectorPathData
import kotlin.math.abs
import kotlin.math.hypot

/** Opérations pures sur un chemin vectoriel : ajouter un point, simplifier, redimensionner. */
object VectorPathOps {
    private const val MAX_NODES = 4096

    data class Bounds(val left: Float, val top: Float, val right: Float, val bottom: Float)

    fun bounds(path: VectorPathData): Bounds? {
        if (path.nodes.isEmpty()) return null
        return Bounds(
            path.nodes.minOf { it.x },
            path.nodes.minOf { it.y },
            path.nodes.maxOf { it.x },
            path.nodes.maxOf { it.y },
        )
    }

    private fun segmentCount(path: VectorPathData) =
        if (path.nodes.size < 2) 0 else if (path.closed) path.nodes.size else path.nodes.size - 1

    /**
     * Ajoute un point au milieu du segment qui suit [after] (le plus long si [after] est hors du chemin), sans changer
     * la courbe (découpe de de Casteljau). Renvoie le chemin et l'indice du point créé.
     */
    fun insertNode(path: VectorPathData, after: Int): Pair<VectorPathData, Int> {
        val count = segmentCount(path)
        if (count == 0 || path.nodes.size >= MAX_NODES) return path to -1
        val segment = if (after in 0 until count) {
            after
        } else {
            (0 until count).maxBy { i ->
                val a = path.nodes[i]
                val b = path.nodes[(i + 1) % path.nodes.size]
                hypot(b.x - a.x, b.y - a.y)
            }
        }
        val next = (segment + 1) % path.nodes.size
        val a = path.nodes[segment]
        val b = path.nodes[next]
        fun mid(p: Float, q: Float) = (p + q) / 2f
        val abX = mid(a.x, a.outX)
        val abY = mid(a.y, a.outY)
        val bcX = mid(a.outX, b.inX)
        val bcY = mid(a.outY, b.inY)
        val cdX = mid(b.inX, b.x)
        val cdY = mid(b.inY, b.y)
        val inX = mid(abX, bcX)
        val inY = mid(abY, bcY)
        val outX = mid(bcX, cdX)
        val outY = mid(bcY, cdY)
        val node = VectorNodeData(
            mid(inX, outX), mid(inY, outY), inX, inY, outX, outY, mid(a.width, b.width),
        )
        val nodes = path.nodes.toMutableList()
        nodes[segment] = a.copy(outX = abX, outY = abY)
        nodes[next] = nodes[next].copy(inX = cdX, inY = cdY)
        nodes.add(segment + 1, node)
        return path.copy(nodes = nodes) to segment + 1
    }

    /**
     * Retire les points qui s'écartent de moins de [tolerancePx] de la ligne reliant leurs voisins conservés
     * (Ramer-Douglas-Peucker). Les tangentes des points restants sont allongées selon la longueur absorbée.
     */
    fun simplify(path: VectorPathData, tolerancePx: Float): VectorPathData {
        val n = path.nodes.size
        if (n <= 2 || !(tolerancePx > 0f)) return path
        // Un chemin fermé est déroulé en répétant son premier point.
        val points = if (path.closed) path.nodes + path.nodes.first() else path.nodes
        val kept = sortedSetOf(0, points.lastIndex)
        if (path.closed) kept.add(points.indices.maxBy { hypot(points[it].x - points[0].x, points[it].y - points[0].y) })
        val pending = ArrayDeque(kept.toList().zipWithNext())
        while (pending.isNotEmpty()) {
            val (first, last) = pending.removeLast()
            var worst = -1
            var distance = tolerancePx
            for (i in first + 1 until last) {
                val d = distanceToSegment(points[i], points[first], points[last])
                if (d > distance) {
                    worst = i
                    distance = d
                }
            }
            if (worst >= 0) {
                kept.add(worst)
                pending.add(first to worst)
                pending.add(worst to last)
            }
        }
        val indices = kept.toList().let { if (path.closed) it.dropLast(1) else it }
        if (indices.size == n || (path.closed && indices.size < VectorEditState.MIN_NODE_COUNT_CLOSED)) return path
        val nodes = indices.mapIndexed { k, i ->
            val node = path.nodes[i]
            val previous = if (k > 0) indices[k - 1] else if (path.closed) indices.last() else i
            val following = if (k < indices.lastIndex) indices[k + 1] else if (path.closed) indices.first() else i
            val before = Math.floorMod(i - previous, n).coerceAtLeast(1).toFloat()
            val after = Math.floorMod(following - i, n).coerceAtLeast(1).toFloat()
            node.copy(
                inX = node.x + (node.inX - node.x) * before,
                inY = node.y + (node.inY - node.y) * before,
                outX = node.x + (node.outX - node.x) * after,
                outY = node.y + (node.outY - node.y) * after,
            )
        }
        return path.copy(nodes = nodes)
    }

    private fun distanceToSegment(p: VectorNodeData, a: VectorNodeData, b: VectorNodeData): Float {
        val dx = b.x - a.x
        val dy = b.y - a.y
        val lengthSq = dx * dx + dy * dy
        val t = if (lengthSq > 1e-6f) (((p.x - a.x) * dx + (p.y - a.y) * dy) / lengthSq).coerceIn(0f, 1f) else 0f
        return hypot(a.x + dx * t - p.x, a.y + dy * t - p.y)
    }

    /**
     * Redimensionne le chemin depuis son coin haut gauche pour que son coin bas droit suive le doigt. Une dimension
     * nulle (trait droit horizontal ou vertical) reste inchangée.
     */
    fun resize(path: VectorPathData, newRight: Float, newBottom: Float): VectorPathData {
        val b = bounds(path) ?: return path
        if (!newRight.isFinite() || !newBottom.isFinite()) return path
        fun factor(from: Float, to: Float, origin: Float) =
            if (abs(from - origin) < 1f) 1f else ((to - origin) / (from - origin)).coerceIn(0.05f, 20f)
        val sx = factor(b.right, newRight, b.left)
        val sy = factor(b.bottom, newBottom, b.top)
        fun x(v: Float) = b.left + (v - b.left) * sx
        fun y(v: Float) = b.top + (v - b.top) * sy
        return path.copy(
            nodes = path.nodes.map {
                it.copy(x = x(it.x), y = y(it.y), inX = x(it.inX), inY = y(it.inY), outX = x(it.outX), outY = y(it.outY))
            },
        )
    }
}
