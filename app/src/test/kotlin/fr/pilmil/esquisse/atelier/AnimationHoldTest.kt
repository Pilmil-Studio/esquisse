package fr.pilmil.esquisse.atelier

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class AnimationHoldTest {
    @Test
    fun holdDefaultsToOneAndClamps() {
        val holds = mapOf(1 to 0, 2 to 5, 3 to 40)
        assertEquals(1, AnimationHoldMath.holdFor(99, holds))
        assertEquals(1, AnimationHoldMath.holdFor(1, holds))
        assertEquals(5, AnimationHoldMath.holdFor(2, holds))
        assertEquals(AnimationHoldMath.MAX_HOLD, AnimationHoldMath.holdFor(3, holds))
    }

    @Test
    fun withHoldClampsRangeAndDropsDefault() {
        var holds = emptyMap<Int, Int>()
        holds = AnimationHoldMath.withHold(holds, layerId = 10, count = 3)
        assertEquals(3, holds[10])

        holds = AnimationHoldMath.withHold(holds, layerId = 10, count = 100)
        assertEquals(AnimationHoldMath.MAX_HOLD, holds[10])

        holds = AnimationHoldMath.withHold(holds, layerId = 10, count = 0)
        assertFalse(holds.containsKey(10))
        assertEquals(1, AnimationHoldMath.holdFor(10, holds))
    }

    @Test
    fun totalTicksSumsFrameHolds() {
        val frames = listOf(10, 20, 30)
        assertEquals(3, AnimationHoldMath.totalTicks(frames, emptyMap()))

        val holds = mapOf(10 to 2, 30 to 4)
        assertEquals(7, AnimationHoldMath.totalTicks(frames, holds))
        assertEquals(0, AnimationHoldMath.totalTicks(emptyList(), holds))
    }

    @Test
    fun tickToLayerIndexMapsAndWraps() {
        val frames = listOf(10, 20, 30)
        val holds = mapOf(10 to 2, 30 to 3) // holds: 2, 1, 3 -> total 6
        assertEquals(0, AnimationHoldMath.tickToLayerIndex(0, frames, holds))
        assertEquals(0, AnimationHoldMath.tickToLayerIndex(1, frames, holds))
        assertEquals(1, AnimationHoldMath.tickToLayerIndex(2, frames, holds))
        assertEquals(2, AnimationHoldMath.tickToLayerIndex(3, frames, holds))
        assertEquals(2, AnimationHoldMath.tickToLayerIndex(4, frames, holds))
        assertEquals(2, AnimationHoldMath.tickToLayerIndex(5, frames, holds))
        assertEquals(0, AnimationHoldMath.tickToLayerIndex(6, frames, holds))
        assertEquals(2, AnimationHoldMath.tickToLayerIndex(-1, frames, holds))
        assertEquals(0, AnimationHoldMath.tickToLayerIndex(0, emptyList(), holds))
    }

    @Test
    fun expandFrameIdsRepeatsHeldFrames() {
        val frames = listOf(10, 20, 30)
        val holds = mapOf(10 to 2, 30 to 3)
        assertEquals(listOf(10, 10, 20, 30, 30, 30), AnimationHoldMath.expandFrameIds(frames, holds))
        assertTrue(AnimationHoldMath.expandFrameIds(emptyList(), holds).isEmpty())
    }

    @Test
    fun frameDelayScalesWithHold() {
        val single = AnimationHoldMath.frameDelayMs(fps = 10, holdCount = 1)
        val triple = AnimationHoldMath.frameDelayMs(fps = 10, holdCount = 3)
        assertEquals(100L, single)
        assertEquals(300L, triple)
    }
}
