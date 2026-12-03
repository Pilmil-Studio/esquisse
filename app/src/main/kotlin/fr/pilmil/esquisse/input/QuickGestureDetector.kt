package fr.pilmil.esquisse.input

import fr.pilmil.esquisse.prefs.QuickGesture
import kotlin.math.abs
import kotlin.math.hypot

/**
 * Gestes rapides (retour d'essai : « ajouter des motion gestures pour actions rapides »), observés en parallèle de
 * l'arbitre sans consommer les événements :
 * - tap à 4 doigts : 4 doigts posés puis levés en moins de [TAP_MAX_MS], presque immobiles ;
 * - glisser à 3 doigts vers le bas : le centre des 3 doigts descend de [SWIPE_MIN_DP] en moins de [SWIPE_MAX_MS] ;
 * - appui long à 2 doigts : 2 doigts immobiles pendant [HOLD_MS] (vérifié par [tick], appelé à chaque image).
 *
 * Coordonnées en pixels d'écran ; [dpToPx] convertit les seuils. Pure : testable sans Android.
 */
class QuickGestureDetector(private val dpToPx: Float, private val onGesture: (QuickGesture) -> Unit) {
    private var downMs = 0.0
    private var maxPointers = 0
    private var startX = 0f
    private var startY = 0f
    private var startCount = 0
    private var moved = 0f
    private var fired = false
    private var twoSinceMs = -1.0
    var isEnabled: (QuickGesture) -> Boolean = { true }
    private var horizontalSwipe = false
    private var horizontalAnchor = 0f
    private var twoSpan = 0f
    private var twoX = 0f
    private var twoY = 0f

    /** [count] doigts posés, centre ([cx], [cy]) ; [allUp] quand le dernier doigt se lève. */
    fun onEvent(tMs: Double, count: Int, cx: Float, cy: Float, allUp: Boolean, span: Float = 0f) {
        if (maxPointers == 0 && count > 0) {
            downMs = tMs
            fired = false
            horizontalSwipe = false
        }
        if (count != startCount && count > 0) {
            // Nouveau nombre de doigts : on repart de ce centre (les doigts ne se posent jamais au même instant).
            startCount = count
            startX = cx
            startY = cy
            moved = 0f
            if (count == 2) {
                twoSinceMs = tMs
                twoSpan = span
                twoX = cx
                twoY = cy
            } else {
                twoSinceMs = -1.0
            }
        }
        if (count > maxPointers) maxPointers = count
        if (count > 0) {
            moved = maxOf(moved, hypot(cx - startX, cy - startY))
            if (count == 2 && (hypot(cx - twoX, cy - twoY) > STILL_DP * dpToPx ||
                    abs(span - twoSpan) > STILL_DP * dpToPx)
            ) {
                twoSinceMs = -1.0
            }
            if (count == 3 && maxPointers == 3) updateHorizontalSwipe(tMs, cx, cy)
            if (!fired && count == 3 && maxPointers == 3 && tMs - downMs <= SWIPE_MAX_MS &&
                cy - startY > SWIPE_MIN_DP * dpToPx && abs(cx - startX) < (cy - startY) * 0.6f
            ) {
                fire(QuickGesture.THREE_FINGER_SWIPE_DOWN)
            }
        }
        if (allUp) {
            if (!fired && maxPointers == 4 && tMs - downMs <= TAP_MAX_MS && moved < TAP_SLOP_DP * dpToPx) {
                fire(QuickGesture.FOUR_FINGER_TAP)
            }
            reset()
        }
    }

    private fun updateHorizontalSwipe(tMs: Double, x: Float, y: Float) {
        val step = HORIZONTAL_STEP_DP * dpToPx
        if (!horizontalSwipe) {
            val dx = x - startX
            if (fired || tMs - downMs > SWIPE_MAX_MS || abs(dx) < step || abs(y - startY) >= abs(dx) * 0.6f) return
            val gesture = if (dx < 0f) QuickGesture.THREE_FINGER_SWIPE_LEFT else QuickGesture.THREE_FINGER_SWIPE_RIGHT
            if (!isEnabled(gesture)) return
            horizontalAnchor = startX
            horizontalSwipe = true
            fired = true
        }
        while (abs(x - horizontalAnchor) >= step) {
            val left = x < horizontalAnchor
            val gesture = if (left) QuickGesture.THREE_FINGER_SWIPE_LEFT else QuickGesture.THREE_FINGER_SWIPE_RIGHT
            if (isEnabled(gesture)) onGesture(gesture)
            horizontalAnchor += if (left) -step else step
        }
    }

    /** Appelé régulièrement (image) : déclenche l'appui long à 2 doigts. */
    fun tick(tMs: Double) {
        if (!fired && startCount == 2 && twoSinceMs >= 0.0 && tMs - twoSinceMs >= HOLD_MS) {
            fire(QuickGesture.TWO_FINGER_LONG_PRESS)
        }
    }

    fun cancel() {
        fired = false
        reset()
    }

    /** Vrai si un geste rapide vient de partir : l'appelant peut annuler le geste en cours (zoom, trait). */
    val consumed: Boolean get() = fired

    private fun fire(g: QuickGesture) {
        if (!isEnabled(g)) return
        fired = true
        onGesture(g)
    }

    private fun reset() {
        maxPointers = 0
        startCount = 0
        moved = 0f
        twoSinceMs = -1.0
    }

    companion object {
        const val TAP_MAX_MS = 350.0
        const val TAP_SLOP_DP = 24f
        private const val HORIZONTAL_STEP_DP = 56f
        const val SWIPE_MIN_DP = 90f
        const val SWIPE_MAX_MS = 700.0
        const val HOLD_MS = 700.0
        const val STILL_DP = 10f
    }
}
