package fr.pilmil.esquisse.engine

/** `display_flags` de `es_set_present_options` (constantes `ES_PRESENT_*`). */
object PresentFlags {
    private const val GRAYSCALE = 1
    private const val NEGATIVE = 2

    fun of(grayscale: Boolean, negative: Boolean): Int =
        (if (grayscale) GRAYSCALE else 0) or (if (negative) NEGATIVE else 0)
}
