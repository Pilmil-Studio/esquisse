package fr.pilmil.esquisse.brush

import androidx.compose.runtime.compositionLocalOf
import fr.pilmil.esquisse.engine.BrushDynamics
import fr.pilmil.esquisse.engine.BrushOverrides
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.prefs.BrushAdjustment

/** Clé immuable identifiant de manière unique un aperçu de trait de brosse rendu par le moteur. */
data class BrushPreviewKey(
    val presetId: Int,
    val adjustment: BrushAdjustment,
    val colorArgb: Int,
    val opacityMilli: Int,
    val widthPx: Int,
    val heightPx: Int,
) {
    companion object {
        fun of(
            presetId: Int,
            adjustment: BrushAdjustment,
            colorArgb: Int,
            opacity: Float,
            widthPx: Int,
            heightPx: Int,
        ): BrushPreviewKey = BrushPreviewKey(
            presetId = presetId,
            adjustment = adjustment,
            colorArgb = colorArgb,
            opacityMilli = (opacity.coerceIn(0f, 1f) * 1000f).toInt(),
            widthPx = widthPx.coerceIn(BrushPreviewCache.MIN_WIDTH_PX, BrushPreviewCache.MAX_WIDTH_PX),
            heightPx = heightPx.coerceIn(BrushPreviewCache.MIN_HEIGHT_PX, BrushPreviewCache.MAX_HEIGHT_PX),
        )
    }
}

/** Contrat de rendu hors-écran d'un aperçu de trait (RGBA prémultiplié `widthPx * heightPx * 4` octets). */
fun interface BrushPreviewRenderer {
    fun render(
        brushId: Int,
        baseRadiusPx: Float,
        colorArgb: Int,
        opacity: Float,
        overrides: BrushOverrides?,
        dynamics: BrushDynamics?,
        widthPx: Int,
        heightPx: Int,
        outRgba: ByteArray,
    ): Boolean
}

/** Rendu fourni par l'écran de dessin (null sous Paparazzi/JUnit ou hors document ouvert). */
val LocalBrushPreviewRenderer = compositionLocalOf<BrushPreviewRenderer?> { null }

/**
 * Cache LRU borné des aperçus de brosses rendus par le moteur C++.
 * Chaque vignette `240×64` en RGBA8888 occupe ~60 Ko ; à 64 entrées, le plafond est ~3,8 Mo.
 */
class BrushPreviewCache(
    val maxEntries: Int = DEFAULT_MAX_ENTRIES,
) {
    init {
        require(maxEntries > 0) { "maxEntries doit être > 0" }
    }

    private val lock = Any()
    private val map = object : LinkedHashMap<BrushPreviewKey, ByteArray>(maxEntries, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<BrushPreviewKey, ByteArray>?): Boolean =
            size > maxEntries
    }

    fun get(key: BrushPreviewKey): ByteArray? = synchronized(lock) { map[key] }

    fun put(key: BrushPreviewKey, rgba: ByteArray) {
        val expected = key.widthPx * key.heightPx * 4
        if (rgba.size != expected) return
        synchronized(lock) {
            map[key] = rgba
        }
    }

    fun getOrRender(key: BrushPreviewKey, renderer: BrushPreviewRenderer): ByteArray? {
        get(key)?.let { return it }
        val buf = ByteArray(key.widthPx * key.heightPx * 4)
        val ok = renderer.render(
            brushId = key.presetId,
            baseRadiusPx = 0f,
            colorArgb = key.colorArgb,
            opacity = key.opacityMilli / 1000f,
            overrides = key.adjustment.toOverrides(),
            dynamics = key.adjustment.dynamics,
            widthPx = key.widthPx,
            heightPx = key.heightPx,
            outRgba = buf,
        )
        if (!ok) return null
        put(key, buf)
        return buf
    }

    fun size(): Int = synchronized(lock) { map.size }

    fun clear() = synchronized(lock) { map.clear() }

    companion object {
        const val DEFAULT_MAX_ENTRIES = 64
        const val MIN_WIDTH_PX = 16
        const val MAX_WIDTH_PX = 1024
        const val MIN_HEIGHT_PX = 8
        const val MAX_HEIGHT_PX = 512

        /** Cache partagé à l'échelle du processus (plafonné ~3,8 Mo). */
        val shared: BrushPreviewCache = BrushPreviewCache(DEFAULT_MAX_ENTRIES)

        /** Vérifie si le code retour moteur correspond à un succès. */
        fun isEngineOk(rc: Int): Boolean = rc == EsquisseConstants.ES_OK
    }
}
