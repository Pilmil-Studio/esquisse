package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.LinkableLayer
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.FeuilletMeta
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class VariantLayerTransferTest {
    private fun entry(id: String) = FeuilletEntry(
        carnetId = "c1",
        dir = File("/tmp/$id"),
        thumbFile = File("/tmp/$id/thumb.png"),
        meta = FeuilletMeta(id = id, title = "Titre $id", createdAtMs = 1L, updatedAtMs = 1L),
    )

    @Test
    fun excludesCurrentSheetFromTransferableSources() {
        val sources = VariantLayerTransfer.transferableSources(
            listOf(entry("a"), entry("b"), entry("c")),
            currentSheetId = "b",
        )
        assertEquals(listOf("a", "c"), sources.map { it.meta.id })
    }

    @Test
    fun formatsAndCapsTransferredLayerName() {
        assertEquals(
            "Encrage (V2)",
            VariantLayerTransfer.formatTransferredLayerName(LinkableLayer(2, 2, "Encrage"), "V2"),
        )
        assertEquals(
            "Calque 3 (Orig)",
            VariantLayerTransfer.formatTransferredLayerName(LinkableLayer(3, 3, "   "), "Orig"),
        )
        val longName = VariantLayerTransfer.formatTransferredLayerName(
            LinkableLayer(4, 1, "A".repeat(80)),
            "Branche",
        )
        assertEquals(VariantLayerTransfer.MAX_LAYER_NAME_LEN, longName.length)
    }

    @Test
    fun rejectsInvalidSourceLayerIds() {
        assertFalse(VariantLayerTransfer.isValidSourceLayer(LinkableLayer(0, 1, "X")))
        assertFalse(VariantLayerTransfer.isValidSourceLayer(LinkableLayer(1, 0, "X")))
        assertTrue(VariantLayerTransfer.isValidSourceLayer(LinkableLayer(1, 1, "X")))
    }
}
