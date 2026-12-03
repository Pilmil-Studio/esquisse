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
