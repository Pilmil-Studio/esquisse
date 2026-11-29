package fr.pilmil.esquisse.library

import fr.pilmil.esquisse.input.ViewTransform

/**
 * Vue (pan, zoom, rotation) d'un feuillet telle que persistée dans son `meta.json`,
 * avec la taille de l'écran au moment de l'écriture (0 = inconnue).
 */
data class SavedView(
    val panX: Float,
    val panY: Float,
    val zoom: Float,
    val rotationRad: Float,
    val viewWidth: Int = 0,
    val viewHeight: Int = 0,
) {
    fun toTransform(): ViewTransform =
        ViewTransform(panX = panX, panY = panY, zoom = zoom, rotationRad = rotationRad)

    fun toJsonFields(): Map<String, Any?> = linkedMapOf(
        "viewPanX" to panX.toDouble(),
        "viewPanY" to panY.toDouble(),
        "viewZoom" to zoom.toDouble(),
        "viewRotationRad" to rotationRad.toDouble(),
        "viewWidth" to viewWidth,
        "viewHeight" to viewHeight,
    )

    companion object {
        fun of(t: ViewTransform, viewWidth: Int, viewHeight: Int) = SavedView(
            panX = t.panX,
            panY = t.panY,
            zoom = t.zoom,
            rotationRad = t.rotationRad,
            viewWidth = viewWidth,
            viewHeight = viewHeight,
        )

        /** Absent ou invalide (valeur non finie, zoom <= 0) : `null`, donc cadrage par défaut. */
        fun fromJson(map: Map<String, Any?>?): SavedView? {
            if (map == null) return null
            fun f(key: String): Float? =
                (map[key] as? Number)?.toFloat()?.takeIf { it.isFinite() }
            val zoom = f("viewZoom")?.takeIf { it > 0f } ?: return null
            return SavedView(
                panX = f("viewPanX") ?: return null,
                panY = f("viewPanY") ?: return null,
                zoom = zoom,
                rotationRad = f("viewRotationRad") ?: 0f,
                viewWidth = ((map["viewWidth"] as? Number)?.toInt() ?: 0).coerceAtLeast(0),
                viewHeight = ((map["viewHeight"] as? Number)?.toInt() ?: 0).coerceAtLeast(0),
            )
        }
    }
}

/** Vue de départ d'un feuillet ; [restored] = `false` : cadrage par défaut au premier affichage. */
data class InitialView(
    val transform: ViewTransform,
    val restored: Boolean,
    val savedViewWidth: Int = 0,
    val savedViewHeight: Int = 0,
)

object ViewRestore {
    /** Priorité : état d'instance, puis vue persistée, puis cadrage par défaut. */
    fun choose(instance: ViewTransform?, persisted: SavedView?): InitialView = when {
        instance != null -> InitialView(instance, restored = true)
        persisted != null -> InitialView(
            persisted.toTransform(),
            restored = true,
            savedViewWidth = persisted.viewWidth,
            savedViewHeight = persisted.viewHeight,
        )
        else -> InitialView(ViewTransform(), restored = false)
    }

    /**
     * Adapte une vue restaurée à l'écran réel : recentre si la taille a changé, borne le zoom,
     * puis ramène le centre de la feuille dans l'écran pour qu'elle reste visible.
     */
    fun fitToView(
        t: ViewTransform,
        canvasWidth: Int,
        canvasHeight: Int,
        viewWidth: Int,
        viewHeight: Int,
        savedViewWidth: Int = 0,
        savedViewHeight: Int = 0,
    ): ViewTransform {
        if (canvasWidth <= 0 || canvasHeight <= 0 || viewWidth <= 0 || viewHeight <= 0) return t
        var cur = t.clamped()
        if (savedViewWidth > 0 && savedViewHeight > 0 &&
            (savedViewWidth != viewWidth || savedViewHeight != viewHeight)
        ) {
            cur = cur.copy(
                panX = cur.panX + (viewWidth - savedViewWidth) * 0.5f,
                panY = cur.panY + (viewHeight - savedViewHeight) * 0.5f,
            )
        }
        val c = cur.canvasToScreen(canvasWidth * 0.5f, canvasHeight * 0.5f)
        val dx = c.x.coerceIn(0f, viewWidth.toFloat()) - c.x
        val dy = c.y.coerceIn(0f, viewHeight.toFloat()) - c.y
        return cur.copy(panX = cur.panX + dx, panY = cur.panY + dy)
    }
}
