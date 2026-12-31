package fr.pilmil.esquisse.brush

import java.text.Normalizer

/**
 * Logique pure de recherche instantanée, favoris épinglés et brosses récentes (Procreate 5.4 / Infinite Painter / Krita).
 * Clés stables : `p:<presetId>` (essentielle), `e:<extendedId>` (Atelier), `c:<customId>` (personnalisée).
 */
object BrushFilterModel {
    const val MAX_FAVORITES = 24
    const val MAX_RECENTS = 6
    private const val SEP = ","

    fun presetKey(presetId: Int): String = "p:$presetId"
    fun extendedKey(id: String): String = "e:$id"
    fun customKey(id: String): String = "c:$id"

    /** Normalise en minuscules sans accents pour une recherche tolérante multi-langue. */
    fun normalizeQuery(text: String): String {
        val decomposed = Normalizer.normalize(text.trim(), Normalizer.Form.NFD)
        return buildString(decomposed.length) {
            for (ch in decomposed) {
                if (Character.getType(ch) != Character.NON_SPACING_MARK.toInt()) {
                    append(ch.lowercaseChar())
                }
            }
        }
    }

    /** Vrai si [name] contient tous les termes de [query] (insensible à la casse et aux accents). */
    fun matches(name: String, query: String): Boolean {
        val cleanQuery = normalizeQuery(query)
        if (cleanQuery.isEmpty()) return true
        val normalizedName = normalizeQuery(name)
        return cleanQuery.split(' ').filter { it.isNotEmpty() }.all { normalizedName.contains(it) }
    }

    /** Ajoute ou retire une clé favorite en bornant à [MAX_FAVORITES]. */
    fun toggleFavorite(favorites: Set<String>, key: String): Set<String> {
        if (key.isBlank()) return favorites
        if (key in favorites) return favorites - key
        val next = LinkedHashSet<String>(favorites.size + 1)
        next.add(key)
        for (existing in favorites) {
            if (next.size >= MAX_FAVORITES) break
            next.add(existing)
        }
        return next
    }

    /** Enregistre une brosse en tête des récentes (MRU, sans doublon, borné à [MAX_RECENTS]). */
    fun recordRecent(recents: List<String>, key: String): List<String> {
        if (key.isBlank()) return recents
        return buildList(MAX_RECENTS) {
            add(key)
            for (existing in recents) {
                if (size >= MAX_RECENTS) break
                if (existing != key && existing.isNotBlank()) add(existing)
            }
        }
    }

    fun encodeKeys(keys: Collection<String>): String =
        keys.map { it.trim() }.filter { it.isNotEmpty() && !it.contains(SEP) }.joinToString(SEP)

    fun decodeKeys(raw: String?, maxCount: Int = MAX_FAVORITES): List<String> {
        if (raw.isNullOrBlank()) return emptyList()
        return raw.split(SEP)
            .map { it.trim() }
            .filter { it.isNotEmpty() && (it.startsWith("p:") || it.startsWith("e:") || it.startsWith("c:")) }
            .distinct()
            .take(maxCount)
    }
}
