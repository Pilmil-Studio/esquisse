package fr.pilmil.esquisse.canvas

/**
 * Expérimentations A/B du moteur, variante « mesure » seulement : lignes « clé=1 » de diag.txt.
 * Les valeurs reprennent les ES_EXPERIMENT_* de esquisse_engine.h. En release, diag.txt n'est pas lu : 0.
 */
internal object DiagExperiments {
    private val flags = mapOf(
        "lz4_calques" to 1,
        "mipmaps_pointes" to 2,
        "lod_geste" to 4,
    )

    fun flagsFrom(switches: Map<String, Boolean>): Int =
        flags.entries.fold(0) { mask, (key, bit) -> if (switches[key] == true) mask or bit else mask }
}
