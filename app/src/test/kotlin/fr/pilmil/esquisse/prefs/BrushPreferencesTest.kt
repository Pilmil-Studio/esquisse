package fr.pilmil.esquisse.prefs

import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.ui.ALL_BRUSHES
import fr.pilmil.esquisse.ui.ALL_BRUSHES_INCLUDING_ERASER
import fr.pilmil.esquisse.ui.ERASER_DESCRIPTOR
import fr.pilmil.esquisse.ui.getBrushDescriptor
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test

class BrushPreferencesTest {

    @Test
    fun brushCatalogHasExpectedDefaultRanges() {
        val pen = getBrushDescriptor(EsquisseConstants.BRUSH_PEN)
        assertEquals(1f, pen.minSizePx, 1e-4f)
        assertEquals(24f, pen.maxSizePx, 1e-4f)
        assertEquals(3f, pen.defaultSizePx, 1e-4f)
        assertEquals(1.0f, pen.defaultOpacity, 1e-4f)

        val pencil = getBrushDescriptor(EsquisseConstants.BRUSH_PENCIL)
        assertEquals(1f, pencil.minSizePx, 1e-4f)
        assertEquals(32f, pencil.maxSizePx, 1e-4f)
        assertEquals(4f, pencil.defaultSizePx, 1e-4f)
        assertEquals(0.90f, pencil.defaultOpacity, 1e-4f)

        val marker = getBrushDescriptor(EsquisseConstants.BRUSH_MARKER)
        assertEquals(4f, marker.minSizePx, 1e-4f)
        assertEquals(64f, marker.maxSizePx, 1e-4f)
        assertEquals(14f, marker.defaultSizePx, 1e-4f)
        assertEquals(1.0f, marker.defaultOpacity, 1e-4f)

        val brush = getBrushDescriptor(EsquisseConstants.BRUSH_BRUSH)
        assertEquals(2f, brush.minSizePx, 1e-4f)
        assertEquals(96f, brush.maxSizePx, 1e-4f)
        assertEquals(16f, brush.defaultSizePx, 1e-4f)
        assertEquals(0.85f, brush.defaultOpacity, 1e-4f)

        val watercolor = getBrushDescriptor(EsquisseConstants.BRUSH_WATERCOLOR)
        assertEquals(8f, watercolor.minSizePx, 1e-4f)
        assertEquals(160f, watercolor.maxSizePx, 1e-4f)
        assertEquals(40f, watercolor.defaultSizePx, 1e-4f)
        assertEquals(0.60f, watercolor.defaultOpacity, 1e-4f)

        val smudge = getBrushDescriptor(EsquisseConstants.BRUSH_SMUDGE)
        assertEquals(4f, smudge.minSizePx, 1e-4f)
        assertEquals(128f, smudge.maxSizePx, 1e-4f)
        assertEquals(24f, smudge.defaultSizePx, 1e-4f)
        assertEquals(0.70f, smudge.defaultOpacity, 1e-4f)

        val eraser = getBrushDescriptor(EsquisseConstants.BRUSH_ERASER)
        assertEquals(2f, eraser.minSizePx, 1e-4f)
        assertEquals(128f, eraser.maxSizePx, 1e-4f)
        assertEquals(16f, eraser.defaultSizePx, 1e-4f)
        assertEquals(1.0f, eraser.defaultOpacity, 1e-4f)
    }

    @Test
    fun fallbackForUnknownBrush() {
        val unknown = getBrushDescriptor(999)
        assertNotNull(unknown)
        assertEquals(ALL_BRUSHES.first().id, unknown.id)
    }

    @Test
    fun perBrushPreferencesDefaultsAndOverrides() {
        val emptyPrefs = UserPrefsData()

        // Quand aucune préférence n'est enregistrée, les valeurs par défaut sont renvoyées
        for (desc in ALL_BRUSHES_INCLUDING_ERASER) {
            assertEquals(desc.defaultSizePx, emptyPrefs.getBrushSize(desc.id, desc.defaultSizePx), 1e-4f)
            assertEquals(desc.defaultOpacity, emptyPrefs.getBrushOpacity(desc.id, desc.defaultOpacity), 1e-4f)
        }

        // On enregistre des tailles et opacités personnalisées pour crayon et plume
        val customSizes = mapOf(
            EsquisseConstants.BRUSH_PENCIL to 12.5f,
            EsquisseConstants.BRUSH_PEN to 8.0f,
        )
        val customOpacities = mapOf(
            EsquisseConstants.BRUSH_PENCIL to 0.5f,
            EsquisseConstants.BRUSH_PEN to 0.75f,
        )
        val updatedPrefs = emptyPrefs.copy(
            brushSizes = customSizes,
            brushOpacities = customOpacities,
        )

        // Les brosses personnalisées doivent renvoyer leurs nouvelles valeurs
        val pencilDesc = getBrushDescriptor(EsquisseConstants.BRUSH_PENCIL)
        assertEquals(12.5f, updatedPrefs.getBrushSize(EsquisseConstants.BRUSH_PENCIL, pencilDesc.defaultSizePx), 1e-4f)
        assertEquals(0.5f, updatedPrefs.getBrushOpacity(EsquisseConstants.BRUSH_PENCIL, pencilDesc.defaultOpacity), 1e-4f)

        val penDesc = getBrushDescriptor(EsquisseConstants.BRUSH_PEN)
        assertEquals(8.0f, updatedPrefs.getBrushSize(EsquisseConstants.BRUSH_PEN, penDesc.defaultSizePx), 1e-4f)
        assertEquals(0.75f, updatedPrefs.getBrushOpacity(EsquisseConstants.BRUSH_PEN, penDesc.defaultOpacity), 1e-4f)

        // Les autres brosses (ex. gomme) restent sur leurs valeurs par défaut
        val eraserDesc = getBrushDescriptor(EsquisseConstants.BRUSH_ERASER)
        assertEquals(eraserDesc.defaultSizePx, updatedPrefs.getBrushSize(EsquisseConstants.BRUSH_ERASER, eraserDesc.defaultSizePx), 1e-4f)
        assertEquals(eraserDesc.defaultOpacity, updatedPrefs.getBrushOpacity(EsquisseConstants.BRUSH_ERASER, eraserDesc.defaultOpacity), 1e-4f)
    }

    @Test
    fun encodeAndDecodeBrushFloatsRoundTrip() {
        val original = mapOf(
            EsquisseConstants.BRUSH_PENCIL to 4.5f,
            EsquisseConstants.BRUSH_PEN to 2.0f,
            EsquisseConstants.BRUSH_ERASER to 32.0f,
            EsquisseConstants.BRUSH_WATERCOLOR to 64.0f,
        )

        val encoded = UserPrefsData.encodeBrushFloats(original)
        val decoded = UserPrefsData.decodeBrushFloats(encoded)

        assertEquals(original.size, decoded.size)
        for ((k, v) in original) {
            assertEquals(v, decoded[k] ?: 0f, 1e-4f)
        }
    }

    @Test
    fun decodeBrushFloatsHandlesInvalidAndEmptyStrings() {
        assertTrue(UserPrefsData.decodeBrushFloats(null).isEmpty())
        assertTrue(UserPrefsData.decodeBrushFloats("").isEmpty())
        assertTrue(UserPrefsData.decodeBrushFloats("   ").isEmpty())

        val corrupted = "0:12.5;invalid;foo:bar;1:notanumber;2:18.0;:"
        val decoded = UserPrefsData.decodeBrushFloats(corrupted)
        assertEquals(2, decoded.size)
        assertEquals(12.5f, decoded[0] ?: 0f, 1e-4f)
        assertEquals(18.0f, decoded[2] ?: 0f, 1e-4f)
    }

    @Test
    fun quickPinchResetDefaultsToFalseAndCanBeOverridden() {
        val emptyPrefs = UserPrefsData()
        assertEquals(false, emptyPrefs.quickPinchReset)
        assertEquals(false, emptyPrefs.allowQuickPinchReset)

        val customPrefs = emptyPrefs.copy(quickPinchReset = true)
        assertEquals(true, customPrefs.quickPinchReset)
        assertEquals(true, customPrefs.allowQuickPinchReset)
    }
}
