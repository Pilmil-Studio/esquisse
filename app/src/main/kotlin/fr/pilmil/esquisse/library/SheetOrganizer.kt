package fr.pilmil.esquisse.library

/** Un nœud de l'arbre des variantes : profondeur 0 = original, 1 = variante directe, etc. */
data class VariantNode(
    val entry: FeuilletEntry,
    val depth: Int,
    /** Dernier enfant de son parent : sert à dessiner le trait de l'arbre (└ plutôt que ├). */
    val isLast: Boolean,
)

/**
 * Ordre des feuillets d'un carnet et arbre des variantes (façon branches Git). Fonctions pures : testables sans Android.
 *
 * Les variantes ne sont jamais séparées de leur original : l'ordre choisi s'applique aux originaux, chaque original est
 * suivi de ses variantes (parcours en profondeur, les plus anciennes d'abord).
 */
object SheetOrganizer {

    fun order(
        sheets: List<FeuilletEntry>,
        sort: SheetSort,
        manualOrder: List<String> = emptyList(),
        pinnedIds: Set<String> = emptySet(),
    ): List<FeuilletEntry> {
        val byId = sheets.associateBy { it.meta.id }
        val roots = sheets.filter { rootIdOf(it.meta.id, byId) == it.meta.id }
        val sortedRoots = sortRoots(roots, sort, manualOrder)
        val pinnedRoots = pinnedRootIds(pinnedIds, byId)
        val orderedRoots = if (pinnedRoots.isEmpty()) {
            sortedRoots
        } else {
            val (pinned, unpinned) = sortedRoots.partition { it.meta.id in pinnedRoots }
            pinned + unpinned
        }
        val children = childrenMap(sheets, byId)
        val out = ArrayList<FeuilletEntry>(sheets.size)
        val seen = HashSet<String>()
        fun visit(e: FeuilletEntry) {
            if (!seen.add(e.meta.id)) return
            out += e
            children[e.meta.id].orEmpty().forEach { visit(it) }
        }
        orderedRoots.forEach { visit(it) }
        // Sécurité : un cycle dans les métadonnées ne doit jamais faire disparaître un feuillet.
        sheets.filter { it.meta.id !in seen }.forEach { out += it }
        return out
    }

    /** Racines des familles désignées par [pinnedIds] parmi [sheets] ; les identifiants absents sont ignorés. */
    fun pinnedRootIds(sheets: List<FeuilletEntry>, pinnedIds: Set<String>): Set<String> {
        if (pinnedIds.isEmpty() || sheets.isEmpty()) return emptySet()
        return pinnedRootIds(pinnedIds, sheets.associateBy { it.meta.id })
    }

    /** Indique si la famille de [anyId] fait partie des familles épinglées [pinnedIds]. */
    fun isFamilyPinned(sheets: List<FeuilletEntry>, anyId: String, pinnedIds: Set<String>): Boolean {
        if (pinnedIds.isEmpty() || sheets.isEmpty()) return false
        val byId = sheets.associateBy { it.meta.id }
        if (anyId !in byId) return false
        return rootIdOf(anyId, byId) in pinnedRootIds(pinnedIds, byId)
    }

    /** Identifiants de tous les feuillets (racines et variantes) appartenant aux familles épinglées [pinnedIds]. */
    fun pinnedMemberIds(sheets: List<FeuilletEntry>, pinnedIds: Set<String>): Set<String> {
        if (pinnedIds.isEmpty() || sheets.isEmpty()) return emptySet()
        val byId = sheets.associateBy { it.meta.id }
        val roots = pinnedRootIds(pinnedIds, byId)
        if (roots.isEmpty()) return emptySet()
        return sheets.mapNotNullTo(LinkedHashSet()) { entry ->
            entry.meta.id.takeIf { rootIdOf(it, byId) in roots }
        }
    }

    private fun pinnedRootIds(pinnedIds: Set<String>, byId: Map<String, FeuilletEntry>): Set<String> {
        if (pinnedIds.isEmpty()) return emptySet()
        val resolved = LinkedHashSet<String>()
        for (id in pinnedIds) {
            if (id in byId) {
                resolved += rootIdOf(id, byId)
            }
        }
        return resolved
    }

    /** Ordre des originaux seuls (sans les variantes), utile pour l'export PDF et l'ordre manuel. */
    fun sortRoots(roots: List<FeuilletEntry>, sort: SheetSort, manualOrder: List<String>): List<FeuilletEntry> = when (sort) {
        SheetSort.RECENT -> roots.sortedByDescending { it.meta.updatedAtMs }
        SheetSort.CREATED -> roots.sortedBy { it.meta.createdAtMs }
        SheetSort.NAME -> roots.sortedWith(compareBy(String.CASE_INSENSITIVE_ORDER) { it.meta.title })
        SheetSort.MANUAL -> {
            val index = manualOrder.withIndex().associate { (i, id) -> id to i }
            // Feuillets absents de l'ordre manuel (créés depuis) : à la fin, du plus ancien au plus récent.
            roots.sortedWith(compareBy<FeuilletEntry> { index[it.meta.id] ?: Int.MAX_VALUE }.thenBy { it.meta.createdAtMs })
        }
    }

    /** Remonte les parents jusqu'à l'original ; un parent manquant ou un cycle arrête la remontée. */
    fun rootIdOf(id: String, byId: Map<String, FeuilletEntry>): String {
        var current = id
        val visited = HashSet<String>()
        while (visited.add(current)) {
            val parent = byId[current]?.meta?.parentId ?: return current
            if (parent !in byId) return current
            current = parent
        }
        return current
    }

    /** Arbre des variantes qui contient [anyId], depuis son original, en parcours en profondeur. */
    fun variantTree(sheets: List<FeuilletEntry>, anyId: String): List<VariantNode> {
        val byId = sheets.associateBy { it.meta.id }
        val root = byId[rootIdOf(anyId, byId)] ?: return emptyList()
        val children = childrenMap(sheets, byId)
        val out = ArrayList<VariantNode>()
        val seen = HashSet<String>()
        fun visit(e: FeuilletEntry, depth: Int, last: Boolean) {
            if (!seen.add(e.meta.id)) return
            out += VariantNode(e, depth, last)
            val kids = children[e.meta.id].orEmpty()
            kids.forEachIndexed { i, k -> visit(k, depth + 1, i == kids.lastIndex) }
        }
        visit(root, 0, true)
        return out
    }

    /** Nombre de variantes (toutes profondeurs) sous l'original de [anyId]. */
    fun variantCount(sheets: List<FeuilletEntry>, anyId: String): Int = (variantTree(sheets, anyId).size - 1).coerceAtLeast(0)

    /** Nom proposé pour une nouvelle variante : « <base> N », N = premier numéro libre dans l'arbre. */
    fun nextBranchName(sheets: List<FeuilletEntry>, anyId: String, base: String): String {
        val used = variantTree(sheets, anyId).mapNotNull { it.entry.meta.branchName }.toSet()
        var n = 1
        while ("$base $n" in used) n++
        return "$base $n"
    }

    /** Déplace [id] à la position [to] dans l'ordre manuel (complété par l'ordre affiché). */
    fun moved(currentOrder: List<String>, id: String, to: Int): List<String> {
        val list = currentOrder.toMutableList()
        val from = list.indexOf(id)
        if (from < 0) return list
        list.removeAt(from)
        list.add(to.coerceIn(0, list.size), id)
        return list
    }

    private fun childrenMap(sheets: List<FeuilletEntry>, byId: Map<String, FeuilletEntry>): Map<String, List<FeuilletEntry>> =
        sheets.mapNotNull { e -> e.meta.parentId?.takeIf { it in byId && it != e.meta.id }?.let { it to e } }
            .groupBy({ it.first }, { it.second })
            .mapValues { (_, v) -> v.sortedBy { it.meta.createdAtMs } }
}
