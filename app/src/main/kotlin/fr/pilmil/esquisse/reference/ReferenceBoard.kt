package fr.pilmil.esquisse.reference

/**
 * Règles de la planche de références : jusqu'à [MAX_IMAGES] fichiers dans le dossier du feuillet, un seul affiché en
 * grand. Le premier garde le nom historique `reference.jpg` : un feuillet à image unique se lit sans migration.
 */
object ReferenceBoard {
    const val MAX_IMAGES = 6

    /** Côté au plus des vignettes de la planche et de la planche contact. */
    const val THUMB_SIDE = 384
    private const val STUDY_POSES = 5

    val FILES: List<String> =
        listOf(ReferenceState.FILE_NAME) + (2..MAX_IMAGES).map { "reference-$it.jpg" }

    fun freeFile(images: List<String>): String? = if (images.size >= MAX_IMAGES) null else FILES.first { it !in images }

    /** Affiche l'image [index] en grand, cadrée entière. */
    fun select(state: ReferenceState, index: Int): ReferenceState = state.copy(
        active = index.coerceIn(0, state.images.lastIndex),
        board = false,
        minimized = false,
        zoom = 1f,
        panX = 0f,
        panY = 0f,
    )

    /** Ajoute [file] (ou le reprend s'il est déjà là) et l'affiche. */
    fun add(state: ReferenceState, file: String): ReferenceState {
        val images = if (file in state.images) state.images else state.images + file
        return select(state.copy(images = images), images.indexOf(file))
    }

    /** Retire l'image affichée ; null quand c'était la dernière. */
    fun removeActive(state: ReferenceState): ReferenceState? {
        if (state.images.size <= 1) return null
        val images = state.images.filterIndexed { i, _ -> i != state.active }
        return select(state.copy(images = images), state.active)
    }

    /** Une pose par image de la planche ; avec une seule image ou aucune, la séance de cinq poses. */
    fun studyPoses(imageCount: Int): Int = if (imageCount >= 2) imageCount else STUDY_POSES
}
