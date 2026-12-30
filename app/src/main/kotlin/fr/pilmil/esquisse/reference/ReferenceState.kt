package fr.pilmil.esquisse.reference

/**
 * État de la fenêtre d'image de référence d'un feuillet (`specs/evolutions/03-image-reference.md`), gardé dans
 * `meta.json`. La référence n'est jamais un calque : ni export, ni journal, ni timelapse. L'image elle-même est le
 * fichier [FILE_NAME] du dossier du feuillet.
 *
 * Position et taille sont en fractions de l'écran, pour rester valables après une rotation ou sur un autre écran.
 * [zoom] et [panX] / [panY] décrivent la vue dans l'image : centre de la vue décalé du centre de l'image, en
 * fractions de la largeur et de la hauteur de l'image.
 */
data class ReferenceState(
    val xFrac: Float,
    val yFrac: Float,
    val widthFrac: Float,
    val minimized: Boolean = false,
    val zoom: Float = 1f,
    val panX: Float = 0f,
    val panY: Float = 0f,
    val opacity: Float = 1f,
    /** Fichiers de la planche, dans le dossier du feuillet (voir [ReferenceBoard]). */
    val images: List<String> = listOf(FILE_NAME),
    /** Image affichée en grand. */
    val active: Int = 0,
    /** Toutes les images côte à côte. */
    val board: Boolean = false,
) {
    val activeFile: String get() = images.getOrElse(active) { FILE_NAME }

    fun sanitized(): ReferenceState = copy(
        xFrac = xFrac.coerceIn(0f, 1f),
        yFrac = yFrac.coerceIn(0f, 1f),
        widthFrac = widthFrac.coerceIn(MIN_WIDTH_FRAC, MAX_WIDTH_FRAC),
        zoom = zoom.coerceIn(1f, MAX_ZOOM),
        panX = panX.coerceIn(-0.5f, 0.5f),
        panY = panY.coerceIn(-0.5f, 0.5f),
        opacity = opacity.coerceIn(MIN_OPACITY, 1f),
        images = images.filter { it in ReferenceBoard.FILES }.distinct().ifEmpty { listOf(FILE_NAME) },
    ).let { it.copy(active = it.active.coerceIn(0, it.images.lastIndex)) }

    fun toJsonFields(): Map<String, Any?> = linkedMapOf<String, Any?>(
        "refX" to xFrac.toDouble(),
        "refY" to yFrac.toDouble(),
        "refWidth" to widthFrac.toDouble(),
        "refMinimized" to minimized,
        "refZoom" to zoom.toDouble(),
        "refPanX" to panX.toDouble(),
        "refPanY" to panY.toDouble(),
        "refOpacity" to opacity.toDouble(),
    ).apply {
        // Image unique : mêmes champs qu'avant la planche.
        if (images != listOf(FILE_NAME)) put("refImages", images)
        if (active != 0) put("refActive", active)
        if (board) put("refBoard", true)
    }

    companion object {
        const val FILE_NAME = "reference.jpg"
        const val MIN_WIDTH_FRAC = 0.20f
        const val MAX_WIDTH_FRAC = 0.70f
        const val DEFAULT_WIDTH_FRAC = 0.30f
        const val MAX_ZOOM = 8f
        const val MIN_OPACITY = 0.30f

        /** Clés de `meta.json` écrites par [toJsonFields] (pour les retirer quand la référence est fermée). */
        val JSON_KEYS = listOf("refX", "refY", "refWidth", "refMinimized", "refZoom", "refPanX", "refPanY", "refOpacity",
            "refImages", "refActive", "refBoard")

        /** Anciens fichiers sans référence, ou valeurs illisibles : `null`. */
        fun fromJson(map: Map<String, Any?>?): ReferenceState? {
            if (map == null) return null
            fun f(key: String): Float? = (map[key] as? Number)?.toFloat()?.takeIf { it.isFinite() }
            val width = f("refWidth")?.takeIf { it > 0f } ?: return null
            return ReferenceState(
                xFrac = f("refX") ?: return null,
                yFrac = f("refY") ?: return null,
                widthFrac = width,
                minimized = map["refMinimized"] == true,
                zoom = f("refZoom") ?: 1f,
                panX = f("refPanX") ?: 0f,
                panY = f("refPanY") ?: 0f,
                opacity = f("refOpacity") ?: 1f,
                images = (map["refImages"] as? List<*>)?.filterIsInstance<String>() ?: listOf(FILE_NAME),
                active = (map["refActive"] as? Number)?.toInt() ?: 0,
                board = map["refBoard"] == true,
            ).sanitized()
        }
    }
}
