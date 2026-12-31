package fr.pilmil.esquisse.atelier

/** Points d'un geste de fluidité, en pixels de toile, avec la pression de chacun (1 au doigt). */
class LiquifyGesture {
    private var xy = FloatArray(INITIAL * 2)
    private var pressure = FloatArray(INITIAL)
    var count = 0
        private set

    fun clear() {
        count = 0
    }

    fun add(x: Float, y: Float, p: Float) {
        if (count >= MAX_POINTS) return
        if (count == pressure.size) {
            xy = xy.copyOf(xy.size * 2)
            pressure = pressure.copyOf(pressure.size * 2)
        }
        xy[2 * count] = x
        xy[2 * count + 1] = y
        pressure[count] = p.coerceIn(0f, 1f)
        count++
    }

    /** Copies à remettre au thread moteur : le geste continue de grandir sur le thread principal. */
    fun xy(): FloatArray = xy.copyOf(count * 2)

    fun pressures(): FloatArray = pressure.copyOf(count)

    private companion object {
        const val INITIAL = 128

        /** Limite du moteur pour un trait de fluidité. */
        const val MAX_POINTS = 20_000
    }
}
