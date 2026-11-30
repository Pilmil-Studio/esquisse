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

/** Compteurs de la pointe émise par le rééchantillonneur (variantes debug et mesure seulement). */
internal object TipCounters {
    const val X = "esq.tipX"
    const val Y = "esq.tipY"
    const val T = "esq.tipT"

    /** Position en dixièmes de pixel. */
    fun position(v: Float): Long = (v * 10f).toLong()

    /** Temps du point en µs modulo 2^31 (reste positif, tient dans un Long de compteur sans saut). */
    fun time(tMs: Double): Long = (tMs * 1000.0).toLong() and 0x7FFFFFFFL

    fun publish(x: Float, y: Float, tMs: Double) {
        if (!Trace.isEnabled()) return
        Trace.setCounter(X, position(x))
        Trace.setCounter(Y, position(y))
        Trace.setCounter(T, time(tMs))
    }
}
