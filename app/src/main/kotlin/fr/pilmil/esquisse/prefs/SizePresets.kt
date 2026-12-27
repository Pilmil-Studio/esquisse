package fr.pilmil.esquisse.prefs

import kotlin.math.abs
import kotlin.math.roundToInt

/** Paliers de taille favoris affichés en encoches sur le curseur de taille (max 4, triés croissant). */
object SizePresets {
    const val MAX_PRESETS = 4
    val DEFAULTS: List<Float> = listOf(4f, 12f, 28f, 64f)

    fun decode(raw: String?): List<Float> {
        if (raw == null) return DEFAULTS
        if (raw.isBlank()) return emptyList()
        return normalize(
            raw.split(",").mapNotNull { token ->
                token.trim().toFloatOrNull()?.takeIf { it.isFinite() && it >= 1f && it <= 1024f }
            },
        )
    }

    fun encode(presets: List<Float>): String =
        normalize(presets).joinToString(",") { it.roundToInt().toString() }

    fun normalize(presets: List<Float>): List<Float> {
        val result = mutableListOf<Float>()
        for (value in presets.sorted()) {
            if (!value.isFinite() || value < 1f) continue
            val rounded = value.roundToInt().toFloat()
            if (result.none { abs(it - rounded) < 0.5f }) {
                result.add(rounded)
            }
            if (result.size >= MAX_PRESETS) break
        }
        return result
    }

    /** Ajoute [valuePx] (dédoublonné à 1 px près). Si déjà plein, remplace le palier le plus proche. */
    fun addPreset(current: List<Float>, valuePx: Float): List<Float> {
        if (!valuePx.isFinite() || valuePx < 1f) return normalize(current)
        val rounded = valuePx.roundToInt().toFloat()
        val existing = normalize(current).toMutableList()
        if (existing.any { abs(it - rounded) < 0.5f }) return existing
        if (existing.size < MAX_PRESETS) {
            existing.add(rounded)
            return normalize(existing)
        }
        val closestIdx = existing.indices.minByOrNull { abs(existing[it] - rounded) } ?: return existing
        existing[closestIdx] = rounded
        return normalize(existing)
    }

    /** Vrai si [removePreset] retirerait un palier pour cette taille (même arrondi). */
    fun contains(current: List<Float>, valuePx: Float): Boolean =
        removePreset(current, valuePx).size < normalize(current).size

    fun removePreset(current: List<Float>, valuePx: Float): List<Float> {
        val rounded = valuePx.roundToInt().toFloat()
        return normalize(current).filterNot { abs(it - rounded) < 0.5f }
    }

    fun presetsInRange(presets: List<Float>, minPx: Float, maxPx: Float): List<Float> =
        normalize(presets).filter { it in minPx..maxPx }

    /** Retourne le palier strictement supérieur dans la plage, sinon boucle vers le plus petit. */
    fun cycleNextPreset(currentPx: Float, presets: List<Float>, minPx: Float, maxPx: Float): Float? {
        val usable = presetsInRange(presets, minPx, maxPx)
        if (usable.isEmpty()) return null
        return usable.firstOrNull { it > currentPx + 0.5f } ?: usable.first()
    }
}
