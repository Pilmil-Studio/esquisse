package fr.pilmil.esquisse.canvas

import android.os.Trace

/**
 * Sections de trace sans allocation : le nom détaillé n'est construit que si une capture est en cours
 * (`Trace.isEnabled()`, API 29) ; sinon la section porte le nom constant, ce qui garde begin/end équilibrés.
 */
internal inline fun traceSection(name: String, detail: () -> String) {
    Trace.beginSection(if (Trace.isEnabled()) detail() else name)
}

internal fun traceEnd() = Trace.endSection()

/** Compteurs de la pointe soumise au rendu front (variantes debug et mesure seulement). */
internal object TipCounters {
    const val X = "esq.tipX"
    const val Y = "esq.tipY"

    /** Position en dixièmes de pixel. */
    fun position(v: Float): Long = (v * 10f).toLong()

    fun publish(x: Float, y: Float) {
        Trace.setCounter(X, position(x))
        Trace.setCounter(Y, position(y))
    }

    fun publishFirstFrameDelay(delayMs: Double) {
        Trace.setCounter("esq.firstTipDelayUs", (delayMs * 1000.0).toLong())
    }
}

/** Logique pure des mesures d'entrée et de cadence (testable en JVM). */
internal object ProbeMath {
    /** 1 doigt, 2 stylet, 3 souris, 4 gomme, 0 inconnu (valeurs de `MotionEvent.TOOL_TYPE_*`). */
    fun toolCode(toolType: Int): Long = when (toolType) {
        1 -> 1L
        2 -> 2L
        3 -> 3L
        4 -> 4L
        else -> 0L
    }

    fun roundHz(rate: Float): Long = Math.round(rate).toLong()

    /** Âge en µs d'un échantillon ; une date future (horloges décalées) donne 0. */
    fun ageUs(nowNs: Long, eventNs: Long): Long = ((nowNs - eventNs) / 1000L).coerceAtLeast(0L)
}

/** Fréquence d'écran : ne signale que les changements de valeur arrondie. */
internal class RefreshRateTracker {
    private var last = -1L

    /** Retourne la fréquence arrondie si elle a changé depuis le dernier appel, sinon -1. */
    fun changed(rate: Float): Long {
        val hz = ProbeMath.roundHz(rate)
        if (hz == last) return -1L
        last = hz
        return hz
    }

    /** Oublie la valeur en cache : le prochain appel la renvoie. */
    fun reset() {
        last = -1L
    }
}

/** Gestes terminés sans qu'aucune image front n'ait été soumise (compteur cumulé). */
internal class GestureFrameTracker {
    @Volatile private var active = false

    @Volatile private var framed = false
    var missed = 0L
        private set

    fun down() {
        active = true
        framed = false
    }

    fun frame() {
        framed = true
    }

    /** Fin de geste ; retourne le cumul. */
    fun end(): Long {
        if (active && !framed) missed++
        active = false
        return missed
    }
}

/** Compteurs de l'entrée tactile et de la cadence (traces seulement, sans coût hors capture). */
internal object InputProbe {
    const val REFRESH_HZ = "esq.refreshHz"
    const val TOOL = "esq.tool"
    const val INPUT_AGE_US = "esq.inputAgeUs"
    const val HIST_COUNT = "esq.histCount"
    const val TAP_NO_FRAME = "esq.tapNoFrame"

    private val gesture = GestureFrameTracker()
    private val rate = RefreshRateTracker()

    fun onTouch(event: android.view.MotionEvent, display: android.view.Display?) {
        val masked = event.actionMasked
        val down = masked == android.view.MotionEvent.ACTION_DOWN
        val up = masked == android.view.MotionEvent.ACTION_UP || masked == android.view.MotionEvent.ACTION_CANCEL
        // Le suivi de geste tourne même sans capture pour que le cumul reste cohérent.
        if (down) gesture.down()
        if (up) {
            val missed = gesture.end()
            if (Trace.isEnabled()) Trace.setCounter(TAP_NO_FRAME, missed)
        }
        if (!Trace.isEnabled()) return
        if (down) {
            rate.reset()
            publishRate(display?.refreshRate ?: 60f)
            Trace.setCounter(TOOL, ProbeMath.toolCode(event.getToolType(0)))
        }
        if (down || up || masked == android.view.MotionEvent.ACTION_MOVE) {
            val eventNs = if (android.os.Build.VERSION.SDK_INT >= 34) {
                event.eventTimeNanos
            } else {
                event.eventTime * 1_000_000L
            }
            Trace.setCounter(INPUT_AGE_US, ProbeMath.ageUs(System.nanoTime(), eventNs))
            Trace.setCounter(HIST_COUNT, event.historySize.toLong())
        }
    }

    /** Appelé à chaque image front soumise. */
    fun onFrontFrame(display: android.view.Display?) {
        gesture.frame()
        if (Trace.isEnabled()) publishRate(display?.refreshRate ?: 60f)
    }

    private fun publishRate(displayRate: Float) {
        val hz = rate.changed(displayRate)
        if (hz >= 0L) Trace.setCounter(REFRESH_HZ, hz)
    }
}
