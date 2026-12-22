package fr.pilmil.esquisse.ui

import fr.pilmil.esquisse.engine.EngineLayer
import fr.pilmil.esquisse.prefs.Handedness

/** Résultat d'une bascule rapide gauche/droite de la palette flottante, persisté ensemble. */
data class PaletteFlipResult(
    val dock: PanelDock,
    val handedness: Handedness,
)

/**
 * Règles pures de placement ambidextre et de bascule rapide de la palette flottante
 * (curseur de taille/opacité, bascule outil/gomme et repère de calque).
 */
object FloatingPaletteDock {
    fun defaultFor(handedness: Handedness): PanelDock = PanelDock(
        edge = if (handedness == Handedness.RIGHT_HANDED) DockEdge.LEFT else DockEdge.RIGHT,
        along = 0.5f,
    )

    fun resolve(encodedDock: String?, handedness: Handedness): PanelDock =
        PanelDock.decode(encodedDock) ?: defaultFor(handedness)

    fun handednessFor(edge: DockEdge): Handedness? = when (edge) {
        DockEdge.LEFT -> Handedness.RIGHT_HANDED
        DockEdge.RIGHT -> Handedness.LEFT_HANDED
        DockEdge.TOP, DockEdge.BOTTOM -> null
    }

    /**
     * Bascule immédiatement la palette vers le bord latéral opposé tout en conservant sa hauteur.
     * Si la palette était ancrée en haut ou en bas, elle passe sur le côté opposé au côté par défaut
     * de la main courante (centrée verticalement) afin que le geste ait toujours un effet visible.
     */
    fun flipSide(current: PanelDock, handedness: Handedness): PaletteFlipResult = when (current.edge) {
        DockEdge.LEFT -> PaletteFlipResult(
            dock = PanelDock(DockEdge.RIGHT, current.along.coerceIn(0f, 1f)),
            handedness = Handedness.LEFT_HANDED,
        )
        DockEdge.RIGHT -> PaletteFlipResult(
            dock = PanelDock(DockEdge.LEFT, current.along.coerceIn(0f, 1f)),
            handedness = Handedness.RIGHT_HANDED,
        )
        DockEdge.TOP, DockEdge.BOTTOM -> if (handedness == Handedness.RIGHT_HANDED) {
            PaletteFlipResult(PanelDock(DockEdge.RIGHT, 0.5f), Handedness.LEFT_HANDED)
        } else {
            PaletteFlipResult(PanelDock(DockEdge.LEFT, 0.5f), Handedness.RIGHT_HANDED)
        }
    }

    fun toggleEraser(isEraserSelected: Boolean): Boolean = !isEraserSelected
}

/** Résumé compact de l'état du calque actif affiché dans la palette flottante. */
data class PaletteLayerSummary(
    val activeIndex1Based: Int,
    val layerCount: Int,
    val activeName: String?,
    val isMaskEditing: Boolean,
    val isLocked: Boolean,
) {
    val isVisible: Boolean get() = layerCount > 0 || isMaskEditing

    val badgeText: String
        get() = badgeTextFor()

    fun badgeTextFor(maskBadge: String = "M"): String = when {
        isMaskEditing -> maskBadge
        activeIndex1Based > 0 -> activeIndex1Based.toString()
        else -> ""
    }

    companion object {
        fun fromLayers(
            layers: List<EngineLayer>,
            activeLayerId: Int,
            maskEditNodeId: Int,
            isLocked: Boolean,
        ): PaletteLayerSummary {
            val idx = layers.indexOfFirst { it.id == activeLayerId }
            val name = if (idx >= 0) layers[idx].name.trim().takeIf { it.isNotEmpty() } else null
            return PaletteLayerSummary(
                activeIndex1Based = if (idx >= 0) idx + 1 else 0,
                layerCount = layers.size,
                activeName = name,
                isMaskEditing = maskEditNodeId != 0,
                isLocked = isLocked,
            )
        }
    }
}

/** Calculs purs de progression accessible (TalkBack `setProgress` et pas discrets). */
object SliderAccessibilityMath {
    const val DEFAULT_STEP_COUNT = 10

    fun coerceFraction(target: Float): Float =
        if (target.isFinite()) target.coerceIn(0f, 1f) else 0f

    fun stepFraction(current: Float, deltaSteps: Int, stepCount: Int = DEFAULT_STEP_COUNT): Float {
        val base = coerceFraction(current)
        if (stepCount <= 0) return base
        return (base + deltaSteps.toFloat() / stepCount.toFloat()).coerceIn(0f, 1f)
    }
}
