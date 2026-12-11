package fr.pilmil.esquisse.atelier

/**
 * Mode d'espace de travail d'un feuillet : Carnet (dessin direct) ou Atelier (calques, sélections, guides).
 */
enum class WorkspaceMode {
    CARNET,
    ATELIER,
    ;

    fun toStorage(): String = name

    companion object {
        fun fromStorage(raw: String?): WorkspaceMode {
            val normalized = raw?.trim()?.uppercase() ?: return CARNET
            return entries.firstOrNull { it.name == normalized } ?: CARNET
        }
    }
}

/**
 * Frontière fonctionnelle entre le Carnet et l'Atelier (spécification 18, lot 1).
 */
enum class WorkspaceFeature(
    private val inCarnet: Boolean,
    private val inAtelier: Boolean,
) {
    BASIC_BRUSHES(inCarnet = true, inAtelier = true),
    EXTENDED_BRUSHES(inCarnet = false, inAtelier = true),
    COLOR_AND_RECENT_HISTORY(inCarnet = true, inAtelier = true),
    UNDO_REDO_GESTURES(inCarnet = true, inAtelier = true),
    LAYERS(inCarnet = false, inAtelier = true),
    SELECTION_AND_LASSO(inCarnet = false, inAtelier = true),
    GUIDES_SYMMETRY_PERSPECTIVE(inCarnet = false, inAtelier = true),
    CANVAS_FORMAT_ADVANCED_IO(inCarnet = false, inAtelier = true),
    EXPORT_SHARE(inCarnet = true, inAtelier = true),
    ;

    fun availableIn(mode: WorkspaceMode): Boolean = when (mode) {
        WorkspaceMode.CARNET -> inCarnet
        WorkspaceMode.ATELIER -> inAtelier
    }
}

/**
 * État résultant d'une sortie de l'Atelier vers le Carnet.
 */
data class AtelierExitResult(
    val mode: WorkspaceMode = WorkspaceMode.CARNET,
    val activeBrushId: Int,
    val activeExtendedBrushId: String? = null,
    val activeCustomBrushId: String? = null,
    val shouldCommitSelection: Boolean,
    val shouldClearSelection: Boolean,
)

/**
 * Transition pure lors du retour de l'Atelier vers le Carnet :
 * conserve la brosse active (y compris étendue ou personnalisée) et valide/ferme
 * toute sélection active afin de ne jamais laisser une sélection invisible dans le Carnet.
 */
fun onExitAtelier(
    activeBrushId: Int,
    hasActiveSelection: Boolean,
    activeExtendedBrushId: String? = null,
    activeCustomBrushId: String? = null,
): AtelierExitResult = AtelierExitResult(
    mode = WorkspaceMode.CARNET,
    activeBrushId = activeBrushId,
    activeExtendedBrushId = activeExtendedBrushId,
    activeCustomBrushId = activeCustomBrushId,
    shouldCommitSelection = hasActiveSelection,
    shouldClearSelection = hasActiveSelection,
)
