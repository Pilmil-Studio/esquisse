package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EngineNode

/** Verrou effectif : celui du calque ou de l'un de ses dossiers. [parents] associe chaque nœud à son dossier (0 = racine). */
internal fun lockedInTree(id: Int, locked: Set<Int>, parents: Map<Int, Int>): Boolean {
    var node = id
    val seen = HashSet<Int>()
    while (node != 0 && seen.add(node)) {
        if (node in locked) return true
        node = parents[node] ?: 0
    }
    return false
}

internal fun lockedInTree(id: Int, locked: Set<Int>, nodes: List<EngineNode>): Boolean =
    lockedInTree(id, locked, nodes.associate { it.id to it.parentId })

/** Nom d'une nouvelle variante : la saisie si elle n'est pas vide, sinon le nom proposé automatiquement. */
internal fun variantName(input: String, suggested: String?): String? =
    input.trim().take(MAX_VARIANT_NAME).ifEmpty { suggested }

internal const val MAX_VARIANT_NAME = 60
