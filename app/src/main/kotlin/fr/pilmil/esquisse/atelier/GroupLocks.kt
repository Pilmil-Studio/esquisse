package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EngineNode

/**
 * Verrou de calque et de groupe, à partir de la liste des identifiants verrouillés. Le verrou d'un groupe vaut pour
 * tout son contenu, sans écrire de verrou sur les enfants : le retirer leur rend leur réglage propre.
 */
object GroupLocks {
    /** [id] ou un de ses groupes parents est verrouillé : ses pixels ne changent pas. */
    fun isLocked(nodes: List<EngineNode>, locked: Set<Int>, id: Int): Boolean =
        id in locked || LayerListModel.ancestors(nodes, id).any { it.id in locked }

    /** Un trait est refusé : il écrit dans le masque en édition, sinon dans le calque actif. */
    fun strokeRefused(nodes: List<EngineNode>, locked: Set<Int>, activeId: Int, maskNodeId: Int): Boolean =
        isLocked(nodes, locked, if (maskNodeId != 0) maskNodeId else activeId)

    /** Un groupe parent porte le verrou : celui du nœud ne se règle pas séparément. */
    fun inherited(nodes: List<EngineNode>, locked: Set<Int>, id: Int): Boolean =
        LayerListModel.ancestors(nodes, id).any { it.id in locked }

    /** [id] est un groupe verrouillé ou se trouve dans un groupe verrouillé. */
    fun inLockedGroup(nodes: List<EngineNode>, locked: Set<Int>, id: Int): Boolean =
        inherited(nodes, locked, id) || (id in locked && LayerListModel.find(nodes, id)?.isGroup == true)

    /** Déplacer, supprimer, dissoudre ou aplatir [id] toucherait un groupe verrouillé. */
    fun protectsStructure(nodes: List<EngineNode>, locked: Set<Int>, id: Int): Boolean =
        inLockedGroup(nodes, locked, id) ||
            LayerListModel.subtreeIds(nodes, id).any { it in locked && LayerListModel.find(nodes, it)?.isGroup == true }
}
