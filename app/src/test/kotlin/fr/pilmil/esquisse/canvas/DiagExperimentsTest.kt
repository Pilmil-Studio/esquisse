package fr.pilmil.esquisse.canvas

import org.junit.Assert.assertEquals
import org.junit.Test

class DiagExperimentsTest {
    @Test
    fun aucunInterrupteurAucuneExperimentation() {
        assertEquals(0, DiagExperiments.flagsFrom(emptyMap()))
        assertEquals(0, DiagExperiments.flagsFrom(mapOf("lod_geste" to false, "reechant" to true)))
    }

    @Test
    fun chaqueCleActiveSonBit() {
        assertEquals(1, DiagExperiments.flagsFrom(mapOf("lz4_calques" to true)))
        assertEquals(6, DiagExperiments.flagsFrom(mapOf("mipmaps_pointes" to true, "lod_geste" to true)))
    }
}
