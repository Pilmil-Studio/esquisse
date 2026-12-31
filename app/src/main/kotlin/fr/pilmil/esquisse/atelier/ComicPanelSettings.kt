package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.innovations.ComicPanelLayout
import fr.pilmil.esquisse.innovations.PanelRect

/** Planche de bande dessinée d'un feuillet : calque d'aide affiché sur la feuille, jamais exporté. */
data class ComicPanelSettings(
    val cols: Int = 2,
    val rows: Int = 3,
    val bleedMm: Int = 3,
    val gutterMm: Int = 4,
    val manga: Boolean = false,
) {
    fun normalized() = ComicPanelSettings(
        cols.coerceIn(1, MAX_COLS),
        rows.coerceIn(1, MAX_ROWS),
        bleedMm.coerceIn(0, MAX_BLEED_MM),
        gutterMm.coerceIn(0, MAX_GUTTER_MM),
        manga,
    )

    fun toJson(): Map<String, Any> =
        mapOf("cols" to cols, "rows" to rows, "bleedMm" to bleedMm, "gutterMm" to gutterMm, "manga" to manga)

    /** Fond perdu en pixels de toile. */
    fun bleedPx(dpi: Double): Float = (bleedMm * dpi / MM_PER_INCH).toFloat()

    /** Cases dans l'ordre de lecture (de droite à gauche en manga), en pixels de toile. */
    fun panels(widthPx: Int, heightPx: Int, dpi: Double): List<PanelRect> = ComicPanelLayout.grid(
        cols, rows, widthPx.toFloat(), heightPx.toFloat(), bleedPx(dpi), (gutterMm * dpi / MM_PER_INCH).toFloat(), manga,
    )

    companion object {
        const val MAX_COLS = 4
        const val MAX_ROWS = 6
        const val MAX_BLEED_MM = 10
        const val MAX_GUTTER_MM = 10
        private const val MM_PER_INCH = 25.4
        private const val A4_WIDTH_MM = 210.0

        /** Résolution du feuillet ; sans format papier, la largeur de la toile est prise pour celle d'une A4. */
        fun dpiFor(paperDpi: Int?, widthPx: Int): Double =
            paperDpi?.takeIf { it > 0 }?.toDouble() ?: (widthPx * MM_PER_INCH / A4_WIDTH_MM)

        fun fromJson(raw: Any?): ComicPanelSettings? {
            val map = raw as? Map<*, *> ?: return null
            fun int(key: String, default: Int) = (map[key] as? Number)?.toInt() ?: default
            val base = ComicPanelSettings()
            return ComicPanelSettings(
                int("cols", base.cols),
                int("rows", base.rows),
                int("bleedMm", base.bleedMm),
                int("gutterMm", base.gutterMm),
                map["manga"] == true,
            ).normalized()
        }
    }
}
