package fr.pilmil.esquisse.ui

import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.TextLayerInfo
import fr.pilmil.esquisse.prefs.FontImportError
import fr.pilmil.esquisse.prefs.FontImportResult
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class TextToolFontTest {
    private val imported = "user-Garamond-0011223344556677.ttf"

    private fun layer(fontId: String) =
        TextLayerInfo(x = 1f, y = 2f, fontPx = 40f, angleDeg = 0f, argb = 0, align = 0, fontId = fontId, text = "Bonjour")

    @Test
    fun reopeningALayerKeepsItsImportedFont() {
        val state = TextToolState.editing(7, layer(imported))
        assertEquals(imported, state.fontId)
        assertEquals(imported, state.toLayerInfo(0).fontId)
    }

    @Test
    fun reopeningALayerKeepsItsBuiltInFont() {
        val state = TextToolState.editing(7, layer("mono.ttf"))
        assertNull(state.importedFontId)
        assertEquals("mono.ttf", state.fontId)
    }

    @Test
    fun reopeningALayerKeepsItsLetterSpacing() {
        val state = TextToolState.editing(7, layer("mono.ttf").copy(letterSpacing = 0.2f))
        assertEquals(0.2f, state.toLayerInfo(0).letterSpacing, 0f)
    }

    @Test
    fun choosingABuiltInFontReplacesTheImportedOne() {
        val state = TextToolState().withImportedFont(imported).withBuiltInFont(1)
        assertEquals("serif.ttf", state.fontId)
    }

    @Test
    fun removingAFontOnlyResetsANewText() {
        assertEquals("sans.ttf", TextToolState().withImportedFont(imported).afterFontRemoved(imported).fontId)
        assertEquals(imported, TextToolState.editing(7, layer(imported)).afterFontRemoved(imported).fontId)
        assertEquals(imported, TextToolState().withImportedFont(imported).afterFontRemoved("user-Autre-00.ttf").fontId)
    }

    @Test
    fun theSizeLimitHasItsOwnMessage() {
        assertEquals(R.string.font_import_too_large, fontImportMessage(FontImportResult.Failure(FontImportError.TOO_LARGE)))
        assertEquals(16, FONT_LIMIT_MIB)
        val messages = FontImportError.entries.map { fontImportMessage(FontImportResult.Failure(it)) }
        assertEquals(messages.size, messages.toSet().size)
    }
}
