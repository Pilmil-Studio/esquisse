package fr.pilmil.esquisse.ui

import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.prefs.BrushAdjustment
import fr.pilmil.esquisse.prefs.BrushPack
import fr.pilmil.esquisse.prefs.BrushTipStore
import fr.pilmil.esquisse.prefs.CustomBrush
import fr.pilmil.esquisse.prefs.CustomBrushStore
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class BrushChoiceTest {
    @get:Rule
    val folder = TemporaryFolder()

    private val store by lazy { CustomBrushStore(File(folder.root, "brushes.json")) }
    private val tips by lazy { BrushTipStore(File(folder.root, "tips")) }

    private fun brush(name: String) =
        CustomBrush(id = name, name = name, basePresetId = EsquisseConstants.BRUSH_PENCIL, adjustment = BrushAdjustment())

    @Test
    fun packsWaitForAChoiceAndSingleBrushesEnterAtOnce() {
        val pack = BrushPack.encode(listOf(brush("A"), brush("B")), tips)
        val esq = CustomBrushStore.encodeEsqBrush(brush("C")).toByteArray()

        val plan = BrushImportPlan.of(
            sequenceOf(
                BrushFile("paquet.esqpack", pack),
                BrushFile("C.esqbrush", esq),
                BrushFile("casse.esqpack", byteArrayOf(0x50, 0x4B, 3, 4, 1)),
            ),
            tips,
            store,
        )

        assertEquals(listOf("A", "B"), plan.candidates.map { it.brush.name })
        assertEquals(listOf("C"), plan.direct.added.map { it.name })
        assertEquals(listOf("casse.esqpack"), plan.direct.rejected)
        assertEquals("rien du paquet n'entre sans choix", listOf("C"), store.loadAll().map { it.name })

        val result = plan.confirm(listOf(plan.candidates[1]), tips, store)

        assertEquals(listOf("C", "B"), result.added.map { it.name })
        assertEquals(listOf("C", "B"), store.loadAll().map { it.name })
        assertTrue(result.rejected == listOf("casse.esqpack"))
    }
}
