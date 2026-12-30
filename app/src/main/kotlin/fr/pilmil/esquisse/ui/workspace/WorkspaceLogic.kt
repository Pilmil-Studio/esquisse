package fr.pilmil.esquisse.ui.workspace

import fr.pilmil.esquisse.prefs.Handedness
import fr.pilmil.esquisse.prefs.PanelSide

enum class WorkspaceFormFactor { PHONE, TABLET }

internal const val TABLET_MIN_WIDTH_DP = 600
internal const val TABLET_MIN_HEIGHT_DP = 480

/** Un téléphone en paysage dépasse 600 dp de large mais n'a pas la hauteur des barres de la tablette. */
internal fun workspaceFormFactor(widthDp: Int, heightDp: Int = TABLET_MIN_HEIGHT_DP): WorkspaceFormFactor =
    if (widthDp >= TABLET_MIN_WIDTH_DP && heightDp >= TABLET_MIN_HEIGHT_DP) {
        WorkspaceFormFactor.TABLET
    } else {
        WorkspaceFormFactor.PHONE
    }

/** Éteint, l'hôte n'est pas composé : l'écran de dessin ne paie rien. */
internal fun shouldComposeWorkspaceHost(enabled: Boolean, freeSketch: Boolean): Boolean = enabled && !freeSketch

/** Par défaut, côté opposé aux curseurs (curseurs à gauche pour un droitier). */
internal fun resolvePanelSide(override: PanelSide?, handedness: Handedness): PanelSide =
    override ?: if (handedness == Handedness.RIGHT_HANDED) PanelSide.RIGHT else PanelSide.LEFT

internal fun PanelSide.opposite(): PanelSide = if (this == PanelSide.LEFT) PanelSide.RIGHT else PanelSide.LEFT
