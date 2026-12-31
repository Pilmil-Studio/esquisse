package fr.pilmil.esquisse.input

import android.view.KeyEvent
import kotlin.math.abs
import kotlin.math.roundToInt

/** Actions déclenchées par un clavier physique (tablette avec clavier, Chromebook). */
enum class ShortcutAction {
    UNDO,
    REDO,
    TOOL_BRUSH,
    TOOL_ERASER,
    TOOL_EYEDROPPER,
    TOOL_FILL,
    TOOL_LASSO,
    TOOL_LASSO_FILL,
    TOOL_LASSO_ERASE,
    TOOL_TEXT,
    BRUSH_SMALLER,
    BRUSH_LARGER,
    ZOOM_IN,
    ZOOM_OUT,
    RESET_VIEW,
    TOGGLE_MIRROR,
    TOGGLE_GRAYSCALE,
    TOGGLE_FULLSCREEN,
    NEW_LAYER,
    ESCAPE,
}

object KeyboardShortcuts {
    private const val GROW_FACTOR = 1.18f
    private const val SHRINK_FACTOR = 0.85f

    /**
     * Traduit une touche en action. Les répétitions ne sont acceptées que pour les actions continues
     * (annuler/rétablir, taille de brosse, zoom) afin d'éviter de basculer un outil en boucle.
     */
    fun resolveShortcut(
        keyCode: Int,
        isCtrlOrMeta: Boolean,
        isShift: Boolean,
        isAlt: Boolean,
        isRepeat: Boolean = false,
    ): ShortcutAction? {
        if (isAlt) {
            return if (keyCode == KeyEvent.KEYCODE_L && isShift && !isCtrlOrMeta && !isRepeat) {
                ShortcutAction.TOOL_LASSO_ERASE
            } else {
                null
            }
        }
        val repeatable = (isCtrlOrMeta && keyCode != KeyEvent.KEYCODE_N) ||
            keyCode == KeyEvent.KEYCODE_LEFT_BRACKET ||
            keyCode == KeyEvent.KEYCODE_RIGHT_BRACKET ||
            keyCode == KeyEvent.KEYCODE_EQUALS ||
            keyCode == KeyEvent.KEYCODE_PLUS ||
            keyCode == KeyEvent.KEYCODE_MINUS
        if (isRepeat && !repeatable) return null

        if (isCtrlOrMeta) {
            return when (keyCode) {
                KeyEvent.KEYCODE_Z -> if (isShift) ShortcutAction.REDO else ShortcutAction.UNDO
                KeyEvent.KEYCODE_Y -> ShortcutAction.REDO
                KeyEvent.KEYCODE_N -> if (isShift) ShortcutAction.NEW_LAYER else null
                KeyEvent.KEYCODE_0 -> ShortcutAction.RESET_VIEW
                KeyEvent.KEYCODE_EQUALS, KeyEvent.KEYCODE_PLUS, KeyEvent.KEYCODE_NUMPAD_ADD ->
                    ShortcutAction.ZOOM_IN
                KeyEvent.KEYCODE_MINUS, KeyEvent.KEYCODE_NUMPAD_SUBTRACT ->
                    ShortcutAction.ZOOM_OUT
                else -> null
            }
        }

        return when (keyCode) {
            KeyEvent.KEYCODE_ESCAPE -> ShortcutAction.ESCAPE
            KeyEvent.KEYCODE_B -> ShortcutAction.TOOL_BRUSH
            KeyEvent.KEYCODE_E -> ShortcutAction.TOOL_ERASER
            KeyEvent.KEYCODE_I -> ShortcutAction.TOOL_EYEDROPPER
            KeyEvent.KEYCODE_G -> ShortcutAction.TOOL_FILL
            KeyEvent.KEYCODE_L -> if (isShift) ShortcutAction.TOOL_LASSO_FILL else ShortcutAction.TOOL_LASSO
            KeyEvent.KEYCODE_T -> ShortcutAction.TOOL_TEXT
            KeyEvent.KEYCODE_LEFT_BRACKET -> ShortcutAction.BRUSH_SMALLER
            KeyEvent.KEYCODE_RIGHT_BRACKET -> ShortcutAction.BRUSH_LARGER
            KeyEvent.KEYCODE_EQUALS, KeyEvent.KEYCODE_PLUS, KeyEvent.KEYCODE_NUMPAD_ADD ->
                ShortcutAction.ZOOM_IN
            KeyEvent.KEYCODE_MINUS, KeyEvent.KEYCODE_NUMPAD_SUBTRACT ->
                ShortcutAction.ZOOM_OUT
            KeyEvent.KEYCODE_0 -> ShortcutAction.RESET_VIEW
            KeyEvent.KEYCODE_M -> ShortcutAction.TOGGLE_MIRROR
            KeyEvent.KEYCODE_V -> ShortcutAction.TOGGLE_GRAYSCALE
            KeyEvent.KEYCODE_F11, KeyEvent.KEYCODE_F -> ShortcutAction.TOGGLE_FULLSCREEN
            else -> null
        }
    }

    /** Fait varier la taille de brosse de ~18 % avec un progrès garanti d'au moins 1 px tant que non bornée. */
    fun stepBrushSize(
        currentPx: Float,
        larger: Boolean,
        minPx: Float,
        maxPx: Float,
    ): Float {
        if (maxPx <= minPx) return minPx
        val clamped = currentPx.coerceIn(minPx, maxPx)
        val raw = if (larger) clamped * GROW_FACTOR else clamped * SHRINK_FACTOR
        val stepped = if (abs(raw - clamped) < 1f) {
            if (larger) clamped + 1f else clamped - 1f
        } else {
            raw.roundToInt().toFloat()
        }
        return stepped.coerceIn(minPx, maxPx)
    }
}
