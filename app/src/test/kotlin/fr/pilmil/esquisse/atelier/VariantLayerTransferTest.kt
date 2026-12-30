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
            VariantLayerTransfer.formatTransferredLayerName(LinkableLayer(2, 2, "Encrage"), "V2", "Layer 2"),
        )
        assertEquals(
            "Ebene 3 (Orig)",
            VariantLayerTransfer.formatTransferredLayerName(LinkableLayer(3, 3, "   "), "Orig", "Ebene 3"),
        )
        val longName = VariantLayerTransfer.formatTransferredLayerName(
            LinkableLayer(4, 1, "A".repeat(80)),
            "Branche",
            "Layer 1",
        )
        assertEquals(VariantLayerTransfer.MAX_LAYER_NAME_LEN, longName.length)
        val emojiBoundary = "A".repeat(59) + "\uD83C\uDFA8"
        val safe = VariantLayerTransfer.truncateCodeUnitsSafely(emojiBoundary, 60)
        assertEquals(59, safe.length)
        assertFalse(Character.isHighSurrogate(safe.last()))
    }

    @Test
    fun rejectsInvalidSourceLayerIds() {
        assertFalse(VariantLayerTransfer.isValidSourceLayer(LinkableLayer(0, 1, "X")))
        assertFalse(VariantLayerTransfer.isValidSourceLayer(LinkableLayer(1, 0, "X")))
        assertTrue(VariantLayerTransfer.isValidSourceLayer(LinkableLayer(1, 1, "X")))
    }
}
