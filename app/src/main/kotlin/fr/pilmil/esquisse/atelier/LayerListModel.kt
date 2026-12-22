package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EngineNode
import fr.pilmil.esquisse.engine.EsquisseConstants
import kotlin.math.abs
import kotlin.math.roundToInt

/** Ligne affichée de l'arbre des calques. [nesting] : nombre d'ancêtres (0 à la racine). */
data class LayerTreeRow(
    val node: EngineNode,
    val nesting: Int,
    val hiddenByAncestor: Boolean,
    val parentName: String?,
) {
    /** Niveau annoncé à TalkBack : 1 à la racine. */
    val level: Int get() = nesting + 1
    val effectiveVisible: Boolean get() = node.visible && !hiddenByAncestor
}

/** Place d'un nœud : parent (0 = racine) et rang parmi ses enfants, depuis le bas, compté sans le nœud déplacé. */
data class NodeSpot(val parentId: Int, val index: Int)

/** Cible d'un glisser-déposer : [into] = dans le groupe [rowId] ; [valid] = faux si la profondeur serait dépassée. */
data class DropTarget(val spot: NodeSpot, val rowId: Int, val into: Boolean, val valid: Boolean)

/** Ajout d'un calque : rang à la racine pour `es_layer_add`, puis place finale pour `es_layer_reparent`. */
data class LayerInsertion(val rootIndex: Int, val spot: NodeSpot)

/** Familles de modes de fusion, dans l'ordre du menu. */
enum class BlendFamily { PASS_THROUGH, NORMAL, DARKEN, LIGHTEN, CONTRAST, COMPARISON, COLOR }

object BlendModeFamilies {
    private val layerFamilies: List<Pair<BlendFamily, List<Int>>> = listOf(
        BlendFamily.NORMAL to listOf(EsquisseConstants.BLEND_NORMAL),
        BlendFamily.DARKEN to listOf(
            EsquisseConstants.BLEND_DARKEN,
            EsquisseConstants.BLEND_MULTIPLY,
            EsquisseConstants.BLEND_COLOR_BURN,
        ),
        BlendFamily.LIGHTEN to listOf(
            EsquisseConstants.BLEND_LIGHTEN,
            EsquisseConstants.BLEND_SCREEN,
            EsquisseConstants.BLEND_COLOR_DODGE,
            EsquisseConstants.BLEND_ADD,
        ),
        BlendFamily.CONTRAST to listOf(
            EsquisseConstants.BLEND_OVERLAY,
            EsquisseConstants.BLEND_SOFT_LIGHT,
            EsquisseConstants.BLEND_HARD_LIGHT,
        ),
        BlendFamily.COMPARISON to listOf(EsquisseConstants.BLEND_DIFFERENCE, EsquisseConstants.BLEND_EXCLUSION),
        BlendFamily.COLOR to listOf(
            EsquisseConstants.BLEND_HUE,
            EsquisseConstants.BLEND_SATURATION,
            EsquisseConstants.BLEND_COLOR,
            EsquisseConstants.BLEND_LUMINOSITY,
        ),
    )

    private val groupFamilies =
        listOf(BlendFamily.PASS_THROUGH to listOf(EsquisseConstants.BLEND_PASS_THROUGH)) + layerFamilies

    /** Familles proposées : « Transmettre » n'existe que pour un groupe. */
    fun forNode(isGroup: Boolean): List<Pair<BlendFamily, List<Int>>> = if (isGroup) groupFamilies else layerFamilies
}

/**
 * Modèle pur de la liste de calques. Le moteur numérote du bas (index 0) vers le haut, un groupe précédant ses
 * enfants ; l'interface affiche le haut en premier, l'en-tête d'un groupe au-dessus de ses enfants.
 */
object LayerListModel {
    /** Indentation par niveau et plafond visuel (spec 19, 5.3). */
    const val INDENT_STEP_DP = 16
    const val MAX_VISUAL_INDENT_LEVELS = 4

    /** Demi-hauteur, en fraction de ligne, de la zone centrale d'un groupe : y déposer range dans le groupe. */
    private const val DROP_CENTER = 0.25f

    /** Indice d'affichage (0 = haut de la liste) -> indice moteur. */
    fun engineIndex(size: Int, displayIndex: Int): Int = size - 1 - displayIndex

    /** Indice moteur à passer à `es_layer_move` quand l'élément affiché en [from] est déposé en [to]. */
    @Suppress("UnusedParameter")
    fun moveTarget(size: Int, from: Int, to: Int): Int =
        engineIndex(size, to.coerceIn(0, size - 1))

    /** Liste d'affichage après le déplacement (mise à jour optimiste avant la réponse du moteur). */
    fun <T> reordered(display: List<T>, from: Int, to: Int): List<T> {
        if (from !in display.indices) return display
        val target = to.coerceIn(0, display.size - 1)
        val out = display.toMutableList()
        out.add(target, out.removeAt(from))
        return out
    }

    /** Position d'insertion (moteur) d'un nouveau calque juste au-dessus du calque d'indice moteur [activeEngineIndex]. */
    fun insertAbove(activeEngineIndex: Int, size: Int): Int = (activeEngineIndex + 1).coerceIn(0, size)

    /** Identifiant que le moteur conserve ou choisit après une suppression réussie. */
    fun activeAfterRemove(layerIds: List<Int>, activeId: Int, removedId: Int): Int {
        if (activeId != removedId) return activeId
        val removedIndex = layerIds.indexOf(removedId)
        if (removedIndex < 0 || layerIds.size <= 1) return activeId
        // Le moteur choisit le même indice après retrait, ou le dernier si le retrait était en haut.
        val neighborIndex = if (removedIndex == layerIds.lastIndex) removedIndex - 1 else removedIndex + 1
        return layerIds[neighborIndex]
    }

    // ---- Arbre ----

    fun find(nodes: List<EngineNode>, id: Int): EngineNode? = nodes.firstOrNull { it.id == id }

    /** Enfants directs de [parentId], du bas vers le haut. */
    fun children(nodes: List<EngineNode>, parentId: Int): List<EngineNode> = nodes.filter { it.parentId == parentId }

    /** Ancêtres de [id], du parent à la racine. */
    fun ancestors(nodes: List<EngineNode>, id: Int): List<EngineNode> {
        val byId = nodes.associateBy { it.id }
        val out = ArrayList<EngineNode>()
        var next = byId[id]?.let { byId[it.parentId] }
        while (next != null && out.size < nodes.size) {
            out.add(next)
            next = byId[next.parentId]
        }
        return out
    }

    /** [id] et tous ses descendants. */
    fun subtreeIds(nodes: List<EngineNode>, id: Int): Set<Int> {
        val out = hashSetOf(id)
        var grew = true
        while (grew) {
            grew = false
            for (node in nodes) {
                if (node.parentId in out && out.add(node.id)) grew = true
            }
        }
        return out
    }

    /** Hauteur en groupes du sous-arbre : 0 pour un calque, 1 pour un groupe sans sous-groupe. */
    fun groupLevels(nodes: List<EngineNode>, id: Int): Int {
        if (find(nodes, id)?.isGroup != true) return 0
        return 1 + (children(nodes, id).maxOfOrNull { groupLevels(nodes, it.id) } ?: 0)
    }

    /**
     * Lignes visibles, du haut vers le bas. Les enfants d'un groupe replié (ou de [hiddenChildrenOf], le groupe en
     * cours de glissement) sont omis, sauf avec [expandAll].
     */
    fun visibleRows(
        nodes: List<EngineNode>,
        hiddenChildrenOf: Int = -1,
        expandAll: Boolean = false,
    ): List<LayerTreeRow> {
        val byParent = nodes.groupBy { it.parentId }
        val out = ArrayList<LayerTreeRow>(nodes.size)
        fun emit(parent: EngineNode?, nesting: Int, hidden: Boolean) {
            val list = byParent[parent?.id ?: 0].orEmpty()
            for (i in list.indices.reversed()) {
                val node = list[i]
                out.add(LayerTreeRow(node, nesting, hidden, parent?.name))
                if (node.isGroup && (expandAll || (node.expanded && node.id != hiddenChildrenOf))) {
                    emit(node, nesting + 1, hidden || !node.visible)
                }
            }
        }
        emit(null, 0, false)
        return out
    }

    fun indentDp(nesting: Int): Int = nesting.coerceIn(0, MAX_VISUAL_INDENT_LEVELS) * INDENT_STEP_DP

    /** Vrai si un groupe replié contient le calque actif (à signaler sur son en-tête). */
    fun hidesActive(nodes: List<EngineNode>, group: EngineNode, activeId: Int): Boolean =
        group.isGroup && !group.expanded && ancestors(nodes, activeId).any { it.id == group.id }

    private fun rankOf(nodes: List<EngineNode>, node: EngineNode): Int =
        children(nodes, node.parentId).indexOfFirst { it.id == node.id }

    // ---- Limites ----

    /** Un groupe vide créé dans [parentId] respecte-t-il la profondeur [maxGroupDepth] ? */
    fun canAddGroup(nodes: List<EngineNode>, parentId: Int, maxGroupDepth: Int): Boolean {
        val parentDepth = if (parentId == 0) 0 else ancestors(nodes, parentId).size + 1
        return parentDepth + 1 <= maxGroupDepth
    }

    /** Ranger [id] dans un nouveau groupe respecte-t-il la profondeur ? */
    fun canWrap(nodes: List<EngineNode>, id: Int, maxGroupDepth: Int): Boolean =
        find(nodes, id) != null && ancestors(nodes, id).size + 1 + groupLevels(nodes, id) <= maxGroupDepth

    /** Mêmes refus que le moteur : cycle, parent qui n'est pas un groupe, profondeur qui augmente au-delà. */
    fun canReparent(nodes: List<EngineNode>, id: Int, newParentId: Int, maxGroupDepth: Int): Boolean {
        val node = find(nodes, id) ?: return false
        if (newParentId != 0 && find(nodes, newParentId)?.isGroup != true) return false
        if (newParentId in subtreeIds(nodes, id)) return false
        if (!node.isGroup) return true
        val levels = groupLevels(nodes, id)
        val before = ancestors(nodes, id).size + levels
        val after = (if (newParentId == 0) 0 else ancestors(nodes, newParentId).size + 1) + levels
        return after <= maxGroupDepth || after <= before
    }

    // ---- Places ----

    fun isCurrentSpot(nodes: List<EngineNode>, id: Int, spot: NodeSpot): Boolean {
        val node = find(nodes, id) ?: return false
        return node.parentId == spot.parentId && rankOf(nodes, node) == spot.index
    }

    /** En haut du groupe [groupId] (0 = racine). */
    fun topSpot(nodes: List<EngineNode>, groupId: Int, movingId: Int): NodeSpot =
        NodeSpot(groupId, children(nodes, groupId).count { it.id != movingId })

    /** Juste au-dessus ou au-dessous (à l'écran) du nœud [anchorId]. */
    fun besideSpot(nodes: List<EngineNode>, movingId: Int, anchorId: Int, above: Boolean): NodeSpot {
        val anchor = find(nodes, anchorId) ?: return topSpot(nodes, 0, movingId)
        val rank = children(nodes, anchor.parentId).filter { it.id != movingId }.indexOfFirst { it.id == anchorId }
        return NodeSpot(anchor.parentId, if (above) rank + 1 else rank)
    }

    /** Monter ou descendre parmi les frères ; null au bout. */
    fun stepSpot(nodes: List<EngineNode>, id: Int, up: Boolean): NodeSpot? {
        val node = find(nodes, id) ?: return null
        val target = rankOf(nodes, node) + if (up) 1 else -1
        return if (target in children(nodes, node.parentId).indices) NodeSpot(node.parentId, target) else null
    }

    /** Sortir du groupe : juste au-dessus de l'ancien parent ; null à la racine. */
    fun moveOutSpot(nodes: List<EngineNode>, id: Int): NodeSpot? {
        val parent = find(nodes, id)?.let { find(nodes, it.parentId) } ?: return null
        return NodeSpot(parent.parentId, rankOf(nodes, parent) + 1)
    }

    /** Groupes dans lesquels [id] peut être déplacé, du haut vers le bas. */
    fun moveIntoTargets(nodes: List<EngineNode>, id: Int, maxGroupDepth: Int): List<EngineNode> {
        val parentId = find(nodes, id)?.parentId ?: return emptyList()
        return visibleRows(nodes, expandAll = true).map { it.node }
            .filter { it.isGroup && it.id != parentId && canReparent(nodes, id, it.id, maxGroupDepth) }
    }

    /**
     * Cible quand la ligne [from] est glissée de [offsetRows] lignes. Milieu d'un groupe : dedans ; bord d'une ligne :
     * avant ou après ; entre frères ordinaires : la place de la ligne survolée. Null si rien ne bouge.
     */
    fun dropTarget(
        nodes: List<EngineNode>,
        rows: List<LayerTreeRow>,
        from: Int,
        offsetRows: Float,
        maxGroupDepth: Int,
    ): DropTarget? {
        val dragged = rows.getOrNull(from)?.node ?: return null
        val position = from + offsetRows
        val to = position.roundToInt().coerceIn(0, rows.lastIndex)
        val target = rows[to].node
        if (target.id == dragged.id) return null
        val fraction = position - to
        val onCenter = abs(fraction) <= DROP_CENTER
        val above = if (!target.isGroup && target.parentId == dragged.parentId) {
            to < from
        } else {
            fraction < -DROP_CENTER || (onCenter && to < from)
        }
        // Juste sous l'en-tête d'un groupe déplié, on est visuellement dans le groupe.
        val belowOpenHeader = !above && target.expanded && children(nodes, target.id).any { it.id != dragged.id }
        val into = target.isGroup && (onCenter || belowOpenHeader)
        val spot = if (into) topSpot(nodes, target.id, dragged.id) else besideSpot(nodes, dragged.id, target.id, above)
        if (isCurrentSpot(nodes, dragged.id, spot)) return null
        return DropTarget(spot, target.id, into, canReparent(nodes, dragged.id, spot.parentId, maxGroupDepth))
    }

    /** Arbre après le déplacement (mise à jour optimiste), profondeurs recalculées. */
    fun applyMove(nodes: List<EngineNode>, id: Int, spot: NodeSpot): List<EngineNode> {
        val moving = subtreeIds(nodes, id)
        if (spot.parentId in moving) return nodes
        val block = nodes.filter { it.id in moving }
        if (block.isEmpty()) return nodes
        val rest = nodes.filterNot { it.id in moving }.toMutableList()
        val siblings = children(rest, spot.parentId)
        val at = when {
            spot.index in siblings.indices -> rest.indexOfFirst { it.id == siblings[spot.index].id }
            spot.parentId == 0 -> rest.size
            else -> {
                val parentSubtree = subtreeIds(rest, spot.parentId)
                rest.indexOfLast { it.id in parentSubtree } + 1
            }
        }
        rest.addAll(at.coerceIn(0, rest.size), block.map { if (it.id == id) it.copy(parentId = spot.parentId) else it })
        return rest.map { it.copy(depth = ancestors(rest, it.id).size + if (it.isGroup) 1 else 0) }
    }

    // ---- Règles des actions ----

    fun insertionAbove(nodes: List<EngineNode>, activeId: Int): LayerInsertion {
        val active = find(nodes, activeId)
        if (active == null) {
            val top = children(nodes, 0).size
            return LayerInsertion(top, NodeSpot(0, top))
        }
        val rootAncestor = ancestors(nodes, activeId).lastOrNull() ?: active
        return LayerInsertion(rankOf(nodes, rootAncestor) + 1, NodeSpot(active.parentId, rankOf(nodes, active) + 1))
    }

    /** Il doit rester un calque où dessiner après la suppression de [id] et de son contenu. */
    fun canRemoveSubtree(nodes: List<EngineNode>, id: Int): Boolean {
        val removed = subtreeIds(nodes, id)
        return nodes.any { !it.isGroup && it.id !in removed }
    }

    /** Calque actif après suppression de [removedId] et de son contenu : le plus proche dessous, sinon dessus. */
    fun activeAfterSubtreeRemove(nodes: List<EngineNode>, activeId: Int, removedId: Int): Int {
        val removed = subtreeIds(nodes, removedId)
        if (activeId !in removed) return activeId
        val first = nodes.indexOfFirst { it.id in removed }
        val outside = { node: EngineNode -> !node.isGroup && node.id !in removed }
        val next = nodes.take(first.coerceAtLeast(0)).lastOrNull(outside) ?: nodes.firstOrNull(outside)
        return next?.id ?: -1
    }

    /** Fusion avec le dessous : deux calques frères et adjacents (leurs masques éventuels sont appliqués). */
    fun canMergeDown(nodes: List<EngineNode>, id: Int): Boolean =
        mergeDownTarget(nodes, id) != null

    /** Calque frère immédiatement dessous [id] dans le même parent, s'il peut recevoir une fusion. */
    fun mergeDownTarget(nodes: List<EngineNode>, id: Int): EngineNode? {
        val node = find(nodes, id) ?: return null
        if (node.isGroup) return null
        val below = children(nodes, node.parentId).getOrNull(rankOf(nodes, node) - 1) ?: return null
        return below.takeUnless { it.isGroup }
    }

    /** Vrai si la fusion vers le bas cuit au moins un masque (celui du calque ou celui du dessous). */
    fun mergeDownBakesMasks(nodes: List<EngineNode>, id: Int): Boolean {
        val node = find(nodes, id) ?: return false
        val below = mergeDownTarget(nodes, id) ?: return false
        return node.hasMask || below.hasMask
    }

    /** La base d'écrêtage serait un groupe Transmettre, qui n'a pas de forme propre. */
    fun clipBlockedByPassThrough(nodes: List<EngineNode>, id: Int): Boolean {
        val node = find(nodes, id) ?: return false
        val siblings = children(nodes, node.parentId)
        val base = siblings.take(rankOf(nodes, node)).lastOrNull { !it.clip } ?: return false
        return base.isGroup && base.blendMode == EsquisseConstants.BLEND_PASS_THROUGH
    }

    /** Dissocier perd l'opacité, le masque et le mode d'un groupe isolé autre que Normal. */
    fun ungroupLosesSettings(group: EngineNode): Boolean =
        group.opacity < 1f || group.hasMask ||
            (group.blendMode != EsquisseConstants.BLEND_PASS_THROUGH && group.blendMode != EsquisseConstants.BLEND_NORMAL)

    /** Aplatir un groupe Transmettre l'isole : les modes des enfants n'agissent plus sur le dessous. */
    fun flattenMayChangeLook(nodes: List<EngineNode>, group: EngineNode): Boolean {
        if (group.blendMode != EsquisseConstants.BLEND_PASS_THROUGH) return false
        val inside = subtreeIds(nodes, group.id)
        return nodes.any {
            it.id != group.id && it.id in inside && it.blendMode != EsquisseConstants.BLEND_NORMAL &&
                it.blendMode != EsquisseConstants.BLEND_PASS_THROUGH
        }
    }

    /** Vrai si les calques [ids] sont des frères adjacents (condition du composite de dossier). */
    fun adjacentSiblings(nodes: List<EngineNode>, ids: Set<Int>): Boolean {
        val indices = nodes.indices.filter { nodes[it].id in ids }
        if (indices.isEmpty()) return false
        val parent = nodes[indices.first()].parentId
        return indices.all { nodes[it].parentId == parent } && indices.last() - indices.first() + 1 == indices.size
    }

    /** Premier nom « Groupe n » libre. */
    fun nextGroupName(nodes: List<EngineNode>, format: (Int) -> String): String {
        val used = nodes.mapTo(HashSet()) { it.name }
        var n = 1
        while (format(n) in used) n++
        return format(n)
    }
}
