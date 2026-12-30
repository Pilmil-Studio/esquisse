package fr.pilmil.esquisse.ui.workspace

import fr.pilmil.esquisse.atelier.WorkspaceFeature
import fr.pilmil.esquisse.atelier.WorkspaceMode

/**
 * Outils du menu Outils, chacun rattaché à la fonction de [WorkspaceFeature] qui décide de sa présence. Un outil sans
 * fonction (`null`) ne relève pas de la frontière Carnet / Atelier et reste proposé partout.
 */
enum class WorkspaceTool(val feature: WorkspaceFeature?) {
    SELECTION(WorkspaceFeature.SELECTION_AND_LASSO),
    LASSO_FILL(WorkspaceFeature.SELECTION_AND_LASSO),
    LASSO_ERASE(WorkspaceFeature.SELECTION_AND_LASSO),
    FILL(WorkspaceFeature.SELECTION_AND_LASSO),
    GRADIENT(WorkspaceFeature.SELECTION_AND_LASSO),
    STROKE_PICKER(WorkspaceFeature.UNDO_REDO_GESTURES),
    STROKE_ERASER(WorkspaceFeature.UNDO_REDO_GESTURES),
    VECTOR_EDIT(null),
    TEXT(null),
    LIQUIFY(null),
    RULER(WorkspaceFeature.GUIDES_SYMMETRY_PERSPECTIVE),
    ELLIPSE(WorkspaceFeature.GUIDES_SYMMETRY_PERSPECTIVE),
    PERSPECTIVE(WorkspaceFeature.GUIDES_SYMMETRY_PERSPECTIVE),
    MIRROR(WorkspaceFeature.GUIDES_SYMMETRY_PERSPECTIVE),
    SYMMETRY(WorkspaceFeature.GUIDES_SYMMETRY_PERSPECTIVE),
    GUIDES(WorkspaceFeature.GUIDES_SYMMETRY_PERSPECTIVE),
    TRACE(WorkspaceFeature.GUIDES_SYMMETRY_PERSPECTIVE),
    REFERENCE(null),
    HISTORY(WorkspaceFeature.UNDO_REDO_GESTURES),
    VARIANTS(WorkspaceFeature.UNDO_REDO_GESTURES),
    ANIMATION(null),
    FULLSCREEN(null),
    FREE_SKETCH(null),
    GUIDE(null),
    ;

    fun availableIn(mode: WorkspaceMode): Boolean = feature?.availableIn(mode) ?: true
}

/** Onglets du panneau Atelier, rattachés à la même source que le menu Outils. */
enum class AtelierTab(val feature: WorkspaceFeature) {
    LAYERS(WorkspaceFeature.LAYERS),
    TOOLS(WorkspaceFeature.SELECTION_AND_LASSO),
    CANVAS(WorkspaceFeature.CANVAS_FORMAT_ADVANCED_IO),
    FILES(WorkspaceFeature.CANVAS_FORMAT_ADVANCED_IO),
    ;

    companion object {
        fun visibleIn(mode: WorkspaceMode): List<AtelierTab> = entries.filter { it.feature.availableIn(mode) }
    }
}
