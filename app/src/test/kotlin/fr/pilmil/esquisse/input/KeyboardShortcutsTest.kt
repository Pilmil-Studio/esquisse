package fr.pilmil.esquisse.input

import android.view.KeyEvent
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class KeyboardShortcutsTest {
    @Test
    fun modifierShortcutsResolveCorrectly() {
        assertEquals(ShortcutAction.UNDO, KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_Z, isCtrlOrMeta = true, isShift = false, isAlt = false))
        assertEquals(ShortcutAction.REDO, KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_Z, isCtrlOrMeta = true, isShift = true, isAlt = false))
        assertEquals(ShortcutAction.REDO, KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_Y, isCtrlOrMeta = true, isShift = false, isAlt = false))
        assertEquals(ShortcutAction.NEW_LAYER, KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_N, isCtrlOrMeta = true, isShift = true, isAlt = false))
        assertEquals(ShortcutAction.RESET_VIEW, KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_0, isCtrlOrMeta = true, isShift = false, isAlt = false))
        assertNull(KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_Z, isCtrlOrMeta = true, isShift = false, isAlt = true))
    }

    @Test
    fun toolAndViewShortcutsIgnoreRepeatsForToggles() {
        assertEquals(ShortcutAction.TOOL_BRUSH, KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_B, false, false, false))
        assertEquals(ShortcutAction.TOOL_ERASER, KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_E, false, false, false))
        assertEquals(ShortcutAction.TOOL_LASSO, KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_L, false, false, false))
        assertEquals(ShortcutAction.TOOL_LASSO_FILL, KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_L, false, true, false))
        assertEquals(ShortcutAction.TOOL_LASSO_ERASE, KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_L, false, true, true))
        assertEquals(ShortcutAction.TOGGLE_FULLSCREEN, KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_F11, false, false, false))
        assertNull(KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_M, false, false, false, isRepeat = true))
        assertEquals(ShortcutAction.BRUSH_LARGER, KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_RIGHT_BRACKET, false, false, false, isRepeat = true))
        assertEquals(ShortcutAction.BRUSH_SMALLER, KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_LEFT_BRACKET, false, false, false, isRepeat = true))
        assertEquals(ShortcutAction.UNDO, KeyboardShortcuts.resolveShortcut(KeyEvent.KEYCODE_Z, true, false, false, isRepeat = true))
    }

    @Test
    fun stepBrushSizeAlwaysMakesProgressInsideBounds() {
        val upSmall = KeyboardShortcuts.stepBrushSize(2f, larger = true, minPx = 1f, maxPx = 100f)
        assertTrue(upSmall > 2f)
        val downSmall = KeyboardShortcuts.stepBrushSize(2f, larger = false, minPx = 1f, maxPx = 100f)
        assertTrue(downSmall < 2f)
        assertEquals(100f, KeyboardShortcuts.stepBrushSize(99f, larger = true, minPx = 1f, maxPx = 100f), 1e-4f)
        assertEquals(1f, KeyboardShortcuts.stepBrushSize(1f, larger = false, minPx = 1f, maxPx = 100f), 1e-4f)
    }

    @Test
    fun creationShortcutIgnoresKeyRepeat() {
        assertNull(
            KeyboardShortcuts.resolveShortcut(
                KeyEvent.KEYCODE_N, isCtrlOrMeta = true, isShift = true, isAlt = false, isRepeat = true,
            ),
        )
    }
}
