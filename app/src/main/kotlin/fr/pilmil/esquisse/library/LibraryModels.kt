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

data class CarnetMeta(
    val id: String,
    val title: String,
    val coverColorArgb: Int = DEFAULT_COVER_COLOR,
    val createdAtMs: Long,
    val updatedAtMs: Long,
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
    val perspective: fr.pilmil.esquisse.atelier.PerspectiveGuideState? = null,
)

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
