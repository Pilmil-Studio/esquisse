package fr.pilmil.esquisse.canvas

import android.util.Log
import fr.pilmil.esquisse.BuildConfig

/**
 * Mesure de latence : statistiques toutes les 60 images, tag « EsqPerf ».
 * Inactive hors debug et variante « mesure » (`BuildConfig.DIAGNOSTIC_LOGS`).
 */
internal object PerfProbe {
    private var n = 0
    private var latSum = 0.0
    private var latMax = 0.0
    private var addSum = 0L
    private var addMax = 0L
    private var renSum = 0L
    private var renMax = 0L

    fun record(latencyMs: Double, addNs: Long, renderNs: Long) {
        if (!BuildConfig.DIAGNOSTIC_LOGS) return
        n++
        latSum += latencyMs
        if (latencyMs > latMax) latMax = latencyMs
        addSum += addNs
        if (addNs > addMax) addMax = addNs
        renSum += renderNs
        if (renderNs > renMax) renMax = renderNs
        if (n >= 60) {
            Log.i(
                "EsqPerf",
                "frames=%d latence moy=%.1f max=%.1f ms | stroke_add moy=%.2f max=%.2f ms | render_front moy=%.2f max=%.2f ms"
                    .format(n, latSum / n, latMax, addSum / n / 1e6, addMax / 1e6, renSum / n / 1e6, renMax / 1e6),
            )
            n = 0; latSum = 0.0; latMax = 0.0; addSum = 0; addMax = 0; renSum = 0; renMax = 0
        }
    }
}
