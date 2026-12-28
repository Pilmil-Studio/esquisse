package fr.pilmil.esquisse.library

import fr.pilmil.esquisse.engine.EsquisseConstants
import java.io.File

/**
 * 5 teintes douces de papier (jamais #FFFFFF pur).
 */
enum class PaperTint(
    val id: String,
    val argb: Int,
) {
    WARM_PAPER("warm_paper", 0xFFF7F4EE.toInt()),
    SOFT_LINEN("soft_linen", 0xFFECEAE4.toInt()),
    GOLDEN_CREAM("golden_cream", 0xFFF5EBD6.toInt()),
    MIST_BLUE("mist_blue", 0xFFEBF0F2.toInt()),
    PALE_SAGE("pale_sage", 0xFFEAEFE8.toInt()),
    ;

    companion object {
        val DEFAULT = WARM_PAPER

        fun fromArgb(argb: Int): PaperTint =
            entries.firstOrNull { it.argb == argb } ?: DEFAULT

        fun fromId(id: String?): PaperTint =
            entries.firstOrNull { it.id == id } ?: DEFAULT
    }
}

/**
 * Textures de papier : intensité du grain affiché (même grain que les brosses texturées). « Lisse » le retire.
 */
enum class PaperTexture(val code: Int, val grain: Float, val label: Int) {
    DRAWING(0, 0.03f, fr.pilmil.esquisse.R.string.paper_texture_drawing),
    SMOOTH(1, 0f, fr.pilmil.esquisse.R.string.paper_texture_smooth),
    VELLUM(2, 0.015f, fr.pilmil.esquisse.R.string.paper_texture_vellum),
    FINE_GRAIN(3, 0.05f, fr.pilmil.esquisse.R.string.paper_texture_fine),
    WATERCOLOR(4, 0.09f, fr.pilmil.esquisse.R.string.paper_texture_watercolor),
    ;

    companion object {
        const val MAX_GRAIN = 0.15f
        fun fromCode(code: Int): PaperTexture = entries.firstOrNull { it.code == code } ?: DRAWING

        /** Texture dont le grain est le plus proche de [grain]. */
        fun nearest(grain: Float): PaperTexture = entries.minBy { kotlin.math.abs(it.grain - grain) }
    }
}

/**
 * Grilles de repère associées au feuillet (identifiants alignés sur `esquisse_engine.h` v2).
 */
enum class GridType(val engineCode: Int) {
    NONE(EsquisseConstants.GRID_NONE),
    DOTS(EsquisseConstants.GRID_DOTS),
    SQUARES(EsquisseConstants.GRID_SQUARES),
    ISO(EsquisseConstants.GRID_ISO),
    THIRDS(EsquisseConstants.GRID_THIRDS),
    ;

    companion object {
        fun fromCode(code: Int): GridType =
            entries.firstOrNull { it.engineCode == code } ?: NONE
    }
}

/** Ordre d'affichage des feuillets d'un carnet (retour d'essai : trier par date, nom, ou à la main). */
enum class SheetSort(val code: String) {
    RECENT("recent"),
    CREATED("created"),
    NAME("name"),
    MANUAL("manual"),
    ;

    companion object {
        fun fromCode(code: String?): SheetSort = entries.firstOrNull { it.code == code } ?: RECENT
    }
}

data class CarnetMeta(
    val id: String,
    val title: String,
    val coverColorArgb: Int = DEFAULT_COVER_COLOR,
    val createdAtMs: Long,
    val updatedAtMs: Long,
    val sheetSort: SheetSort = SheetSort.RECENT,
    /** Ordre manuel des feuillets (identifiants) ; les feuillets absents de la liste viennent après. */
    val sheetOrder: List<String> = emptyList(),
) {
    companion object {
        const val DEFAULT_COVER_COLOR: Int = 0xFFD9CDBA.toInt()
        val COVER_PALETTE: List<Int> = listOf(
            0xFFD9CDBA.toInt(),
            0xFFBAC6CF.toInt(),
            0xFFC4CEBE.toInt(),
            0xFFD9C0BA.toInt(),
            0xFFCEC7D8.toInt(),
        )
    }
}

internal fun List<LayerFolder>.groupHiddenLayerIds(): IntArray =
    asSequence().filter { it.hidden }.flatMap { it.layerIds.asSequence() }.toList().toIntArray()

data class FeuilletMeta(
    val id: String,
    val title: String,
    val paperColorArgb: Int = PaperTint.DEFAULT.argb,
    val gridType: GridType = GridType.NONE,
    val widthPx: Int = 0,
    val heightPx: Int = 0,
    val createdAtMs: Long,
    val updatedAtMs: Long,
    /** Dernière vue (zoom, déplacement, rotation), pour la reprise exacte après arrêt forcé. */
    val view: SavedView? = null,
    /** Fenêtre d'image de référence (évolution 3) ; l'image est `reference.jpg` dans le dossier du feuillet. */
    val reference: fr.pilmil.esquisse.reference.ReferenceState? = null,
    /**
     * `true` si le dessin de départ vient d'une importation ORA / PSD : cet état initial est dans les tuiles et non
     * dans `journal.bin`, donc l'archive « journal seul » ne peut pas le reconstruire.
     */
    val importedBase: Boolean = false,
    val animationMode: Boolean = false,
    val animationFps: Int = 12,
    val animationBgLayerId: Int = -1,
    val animationHolds: Map<Int, Int> = emptyMap(),
    val perspective: fr.pilmil.esquisse.atelier.PerspectiveGuideState? = null,
    /** Variante (branche) : feuillet d'origine, étape de l'historique d'où elle part, nom de branche. */
    val parentId: String? = null,
    val forkStep: Int = 0,
    val branchName: String? = null,
    /** Calques verrouillés (aucun trait, gomme ni remplissage) : identifiants moteur. */
    val lockedLayers: List<Int> = emptyList(),
    /** Calques masqués dans le timelapse MP4 : identifiants moteur. */
    val timelapseHiddenLayers: List<Int> = emptyList(),
    /** Papier : intensité du grain (< 0 : valeur par défaut) et texture ([PaperTexture]). */
    val paperGrain: Float = -1f,
    val paperTexture: Int = 0,
    /** Identifiant de grain lu dans un ORA importé, gardé tel quel ; null : aucun. */
    val paperGrainId: String? = null,
    /** Repères posés sur la toile, en pixels de toile : verticaux (x) et horizontaux (y). */
    val guidesX: List<Float> = emptyList(),
    val guidesY: List<Float> = emptyList(),
    /** Décalque : feuillet affiché en transparence par-dessus la toile (null : aucun), opacité 0..1. */
    val traceSheetId: String? = null,
    val traceOpacity: Float = 0.35f,
    val layerFolders: List<LayerFolder> = emptyList(),
    /** Dernier mode d'espace de travail actif pour ce feuillet (Carnet par défaut). */
    val workspaceMode: fr.pilmil.esquisse.atelier.WorkspaceMode = fr.pilmil.esquisse.atelier.WorkspaceMode.CARNET,
    val physicalPaper: fr.pilmil.esquisse.engine.PaperFormat? = null,
    /** Planche de bande dessinée affichée sur la feuille ; null : aucune. */
    val comicPanels: fr.pilmil.esquisse.atelier.ComicPanelSettings? = null,
) {
    val isVariant: Boolean get() = parentId != null
}

data class FeuilletEntry(
    val carnetId: String,
    val meta: FeuilletMeta,
    val dir: File,
    val thumbFile: File,
) {
    val hasThumb: Boolean
        get() = thumbFile.isFile && thumbFile.length() > 0L
}

data class CarnetEntry(
    val meta: CarnetMeta,
    val dir: File,
    val feuillets: List<FeuilletEntry>,
)
