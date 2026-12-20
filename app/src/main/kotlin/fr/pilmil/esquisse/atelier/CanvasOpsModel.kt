package fr.pilmil.esquisse.atelier

/** Règles de saisie des opérations sur la toile (le moteur plafonne chaque côté à 4096 px). */
object CanvasOpsModel {
    const val MAX_SIDE = 4096

    /** Côté saisi, ou `null` s'il n'est pas un entier de 1 à [MAX_SIDE]. */
    fun parseSide(text: String): Int? = text.trim().toIntOrNull()?.takeIf { it in 1..MAX_SIDE }

    /** Entier saisi (position), ou `null`. */
    fun parseOffset(text: String): Int? = text.trim().toIntOrNull()?.takeIf { it >= 0 }

    /** Hauteur qui garde le rapport largeur / hauteur de la toile pour une nouvelle largeur. */
    fun heightForWidth(newWidth: Int, width: Int, height: Int): Int {
        if (width <= 0 || height <= 0) return newWidth.coerceIn(1, MAX_SIDE)
        val h = (newWidth.toLong() * height + width / 2) / width
        return h.coerceIn(1, MAX_SIDE.toLong()).toInt()
    }

    fun widthForHeight(newHeight: Int, width: Int, height: Int): Int = heightForWidth(newHeight, height, width)

    /** Le cadre de rognage tient dans la toile. */
    fun validCrop(x: Int, y: Int, w: Int, h: Int, canvasW: Int, canvasH: Int): Boolean =
        w >= 1 && h >= 1 && x >= 0 && y >= 0 && x + w <= canvasW && y + h <= canvasH
}
