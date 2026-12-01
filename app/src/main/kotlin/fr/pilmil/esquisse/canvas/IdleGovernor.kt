package fr.pilmil.esquisse.canvas

import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Régulateur du travail de fond (évolution 17, phase 2) : chaque tranche de `engine.idle` ne prend que le temps
 * libre mesuré entre deux images. Il recule dès qu'une image est manquée et avance quand tout est calme. Une tablette
 * puissante range presque tout de suite ; une modeste étale le travail sans à-coups. Classe pure (thread UI),
 * testable sur JVM.
 *
 * Budget d'une tranche = clamp((0,5 × intervalle nominal − coût de la dernière image) × facteur, [MIN_SLICE_US],
 * [maxSliceUs]). Le facteur est divisé par 2 à chaque image manquée (intervalle > 1,5 × nominal), avec un plancher
 * de [MIN_FACTOR], et ne remonte pas pendant [PENALTY_MS] ; ensuite il est multiplié par 1,5 toutes les [CALM_MS]
 * sans image manquée, jusqu'à 1.
 */
class IdleGovernor(maxSliceUs: Int) {

    val maxSliceUs: Int = maxSliceUs.coerceIn(MIN_SLICE_US, MAX_SLICE_US)

    var factor: Double = 1.0
        private set

    /** Images manquées vues depuis la création (diagnostic). */
    var missedFrames: Int = 0
        private set

    private var lastFrameMs = Double.NaN
    private var lastMissMs = Double.NEGATIVE_INFINITY
    private var lastRaiseMs = Double.NEGATIVE_INFINITY

    /** Oublie l'image précédente (reprise après un trait ou une pause) : l'écart suivant n'est pas un manque. */
    fun resetFrameClock() {
        lastFrameMs = Double.NaN
    }

    /** Image vue à [frameMs] (horloge Choreographer) ; [nominalMs] = intervalle de l'écran. */
    fun onFrame(frameMs: Double, nominalMs: Double) {
        val previous = lastFrameMs
        lastFrameMs = frameMs
        if (previous.isNaN() || nominalMs <= 0.0) return
        val interval = frameMs - previous
        if (interval > MISS_RATIO * nominalMs) {
            missedFrames++
            lastMissMs = frameMs
            factor = max(MIN_FACTOR, factor * 0.5)
        } else if (frameMs - lastMissMs >= PENALTY_MS && frameMs - lastRaiseMs >= CALM_MS && factor < 1.0) {
            factor = min(1.0, factor * 1.5)
            lastRaiseMs = frameMs
        }
    }

    /** Budget de la prochaine tranche, en µs. */
    fun budgetUs(nominalMs: Double, lastFrameCostMs: Double): Int {
        val freeUs = (0.5 * nominalMs - max(0.0, lastFrameCostMs)) * 1000.0
        val scaled = (freeUs * factor).roundToInt()
        return scaled.coerceIn(MIN_SLICE_US, maxSliceUs)
    }

    companion object {
        const val MIN_SLICE_US = 1_000
        const val MAX_SLICE_US = 10_000
        const val MIN_FACTOR = 0.125
        const val MISS_RATIO = 1.5
        const val PENALTY_MS = 1_000.0
        const val CALM_MS = 500.0
    }
}
