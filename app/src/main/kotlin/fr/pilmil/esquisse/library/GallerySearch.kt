package fr.pilmil.esquisse.library

import java.text.Normalizer
import java.util.Locale

data class FeuilletSearchResult(
    val feuillet: FeuilletEntry,
    val carnetTitle: String,
)

private val COMBINING_MARKS = Regex("\\p{Mn}+")

internal fun normalizeSearchText(text: String): String {
    val decomposed = Normalizer.normalize(text.trim(), Normalizer.Form.NFD)
    return COMBINING_MARKS.replace(decomposed, "").lowercase(Locale.ROOT)
}

/**
 * Recherche des feuillets par nom à travers tous les carnets (insensible à la casse et aux accents).
 * Les correspondances par préfixe apparaissent en premier, puis par date de modification décroissante.
 */
fun searchFeuillets(carnets: List<CarnetEntry>, query: String): List<FeuilletSearchResult> {
    val needle = normalizeSearchText(query)
    if (needle.isEmpty()) return emptyList()

    val matches = ArrayList<Pair<Boolean, FeuilletSearchResult>>()
    for (carnet in carnets) {
        for (feuillet in carnet.feuillets) {
            val titleNorm = normalizeSearchText(feuillet.meta.title)
            if (titleNorm.contains(needle)) {
                matches += (titleNorm.startsWith(needle)) to FeuilletSearchResult(
                    feuillet = feuillet,
                    carnetTitle = carnet.meta.title,
                )
            }
        }
    }

    matches.sortWith(
        compareByDescending<Pair<Boolean, FeuilletSearchResult>> { it.first }
            .thenByDescending { it.second.feuillet.meta.updatedAtMs },
    )
    return matches.map { it.second }
}
