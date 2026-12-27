package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.library.LayerFolder
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

class LayerRowMathTest {
    @Test
    fun opacityDragStepsAndCommit() {
        assertEquals(0.75f, LayerRowMath.opacityFromDrag(0.5f, 50f, 200f))
        assertEquals(1f, LayerRowMath.opacityFromDrag(0.9f, 100f, 200f))
        assertEquals(0f, LayerRowMath.opacityFromDrag(0.1f, -100f, 200f))
        assertEquals(0.6f, LayerRowMath.stepped(0.5f, 2))
        assertTrue(LayerRowMath.isNeutral(1f))
        assertFalse(LayerRowMath.isNeutral(0.98f))
        assertEquals(85, LayerRowMath.percent(0.854f))
        assertNull(LayerRowMath.commitValue(0.5f, 0.504f))
        assertEquals(0.6f, LayerRowMath.commitValue(0.5f, 0.6f))
    }

    @Test
    fun dropIndexAndThrottleWorkAsExpected() {
        assertEquals(2, LayerRowMath.dropIndex(index = 1, dragPx = 60f, rowPx = 50f, size = 4))
        assertEquals(0, LayerRowMath.dropIndex(index = 0, dragPx = -200f, rowPx = 50f, size = 4))
        assertEquals(3, LayerRowMath.dropIndex(index = 2, dragPx = 400f, rowPx = 50f, size = 4))

        assertTrue(LayerRowMath.shouldEmitLive(lastEmitMs = 0L, nowMs = 10L, value = 0.5f))
        assertFalse(LayerRowMath.shouldEmitLive(lastEmitMs = 100L, nowMs = 120L, value = 0.5f))
        assertTrue(LayerRowMath.shouldEmitLive(lastEmitMs = 100L, nowMs = 120L, value = 1f))
        assertTrue(LayerRowMath.shouldEmitLive(lastEmitMs = 100L, nowMs = 145L, value = 0.5f))
    }

    @Test
    fun eyeStateReflectsFolderVisibility() {
        val folders = listOf(
            LayerFolder(id = "f1", name = "Fond", layerIds = listOf(1, 2), hidden = true),
            LayerFolder(id = "f2", name = "Trait", layerIds = listOf(3), hidden = false),
        )
        assertEquals(LayerEyeState.HIDDEN, LayerRowMath.eyeState(1, visible = false, folders = folders))
        assertEquals(LayerEyeState.VISIBLE_FOLDER_HIDDEN, LayerRowMath.eyeState(2, visible = true, folders = folders))
        assertEquals(LayerEyeState.VISIBLE, LayerRowMath.eyeState(3, visible = true, folders = folders))
    }
}
