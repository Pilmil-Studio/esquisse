package fr.pilmil.esquisse.innovations

/** Piste 18 : Coordonnées de tuiles pour le mode mosaïque 3×3 (Wrap-Around). */
object WrapAroundPreview {
    fun tileOffsets(canvasW: Float, canvasH: Float): List<Point2D> {
        if (canvasW <= 0f || canvasH <= 0f) return emptyList()
        val out = ArrayList<Point2D>(9)
        for (dy in -1..1) {
            for (dx in -1..1) {
                out += Point2D(dx * canvasW, dy * canvasH)
            }
        }
        return out
    }
}

/** Piste 22 : Mini-planche « PureRef » multi-références (2 à 4 vignettes locales). */
data class PinnedReferenceCard(
    val id: String,
    val xDp: Float,
    val yDp: Float,
    val scale: Float = 1.0f,
)

class MultiReferenceBoard(private val maxCards: Int = 4) {
    private val cards = ArrayList<PinnedReferenceCard>()

    fun items(): List<PinnedReferenceCard> = cards.toList()

    fun pin(card: PinnedReferenceCard): Boolean {
        if (cards.size >= maxCards && cards.none { it.id == card.id }) return false
        cards.removeAll { it.id == card.id }
        cards += card
        return true
    }

    fun remove(id: String): Boolean = cards.removeAll { it.id == id }
}
