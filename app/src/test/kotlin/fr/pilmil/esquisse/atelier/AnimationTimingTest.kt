package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EngineNode
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class AnimationTimingTest {
    @Test
    fun oldAndInvalidMetadataUseDefaultHolds() {
        assertEquals(emptyMap<Int, Int>(), AnimationTiming.readHolds(null))
        val metadata = mapOf("1" to 3, "2" to 1, "3" to 120, "4" to 121, "5" to 2.5, "invalid" to 2)
        assertEquals(mapOf(1 to 3, 3 to 120), AnimationTiming.readHolds(metadata))
    }

    @Test
    fun durationsAreCumulativeAndVideoUsesEveryTick() {
        val schedule = AnimationTiming.Schedule(listOf(1, 3, 2))
        assertEquals(6, schedule.totalTicks)
        assertEquals(listOf(0, 1, 1, 1, 2, 2), List(schedule.totalTicks) { schedule.nextIndex() })
        assertNull(schedule.nextIndex())
        assertEquals(83L, AnimationTiming.elapsedMs(1, 12))
        assertEquals(333L, AnimationTiming.elapsedMs(4, 12))
        assertEquals(500L, AnimationTiming.elapsedMs(6, 12))
    }

    @Test
    fun nestedGroupsFormOneFrameAndKeepAnActiveDrawingLayer() {
        val nodes = listOf(
            EngineNode(id = 1, name = "Fond"),
            EngineNode(id = 2, name = "Image", isGroup = true),
            EngineNode(id = 3, name = "Trait", parentId = 2),
            EngineNode(id = 4, name = "Couleurs", isGroup = true, parentId = 2),
            EngineNode(id = 5, name = "Aplat", parentId = 4),
            EngineNode(id = 6, name = "Image suivante"),
            EngineNode(id = 7, name = "Groupe vide", isGroup = true),
        )
        assertEquals(listOf(2, 6), AnimationTiming.frames(nodes, 1).map { it.id })
        assertEquals(3, AnimationTiming.drawingLayer(nodes, 2, 3))
        assertEquals(5, AnimationTiming.drawingLayer(nodes, 2, 6))
    }
}
