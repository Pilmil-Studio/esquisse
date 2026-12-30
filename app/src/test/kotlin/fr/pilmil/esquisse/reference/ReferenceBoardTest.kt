package fr.pilmil.esquisse.reference

import fr.pilmil.esquisse.library.SimpleJson
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ReferenceBoardTest {
    private val single = ReferenceState(0.1f, 0.2f, 0.3f, zoom = 2f, panX = 0.1f)

    @Test
    fun oldSingleImageMetaIsReadAsAOneImageBoard() {
        val old = mapOf("refX" to 0.1, "refY" to 0.2, "refWidth" to 0.3, "refZoom" to 2.0)

        val state = ReferenceState.fromJson(old)!!

        assertEquals(listOf("reference.jpg"), state.images)
        assertEquals("reference.jpg", state.activeFile)
        assertFalse(state.board)
    }

    @Test
    fun singleImageWritesNoBoardField() {
        assertFalse(single.toJsonFields().keys.any { it in listOf("refImages", "refActive", "refBoard") })
    }

    @Test
    fun boardSurvivesARoundTrip() {
        val state = ReferenceBoard.add(ReferenceBoard.add(single, "reference-2.jpg"), "reference-3.jpg")
            .copy(active = 1, board = true)

        val written = SimpleJson.formatObject(state.toJsonFields())

        assertEquals(state, ReferenceState.fromJson(SimpleJson.parseObjectOrNull(written)))
        assertTrue(ReferenceState.JSON_KEYS.containsAll(state.toJsonFields().keys))
    }

    @Test
    fun unknownFileNamesAndOutOfRangeIndexAreDropped() {
        val fields = single.toJsonFields() + mapOf(
            "refImages" to listOf("../meta.json", "reference-2.jpg", "reference-2.jpg", "reference-99.jpg"),
            "refActive" to 7,
        )

        val state = ReferenceState.fromJson(fields)!!

        assertEquals(listOf("reference-2.jpg"), state.images)
        assertEquals(0, state.active)
    }

    @Test
    fun addingShowsTheNewImageUnzoomedUntilTheBoardIsFull() {
        var state = single
        while (true) {
            val file = ReferenceBoard.freeFile(state.images) ?: break
            state = ReferenceBoard.add(state, file)
            assertEquals(file, state.activeFile)
            assertEquals(1f, state.zoom)
            assertEquals(0f, state.panX)
        }

        assertEquals(ReferenceBoard.FILES, state.images)
        assertNull(ReferenceBoard.freeFile(state.images))
    }

    @Test
    fun removingKeepsTheOthersAndReusesTheFreedName() {
        val three = ReferenceBoard.add(ReferenceBoard.add(single, "reference-2.jpg"), "reference-3.jpg")

        val state = ReferenceBoard.removeActive(ReferenceBoard.select(three, 1))!!

        assertEquals(listOf("reference.jpg", "reference-3.jpg"), state.images)
        assertEquals("reference-3.jpg", state.activeFile)
        assertEquals("reference-2.jpg", ReferenceBoard.freeFile(state.images))
        assertNull(ReferenceBoard.removeActive(single))
    }

    @Test
    fun aStudyHasOnePosePerImageFromTwoImages() {
        assertEquals(5, ReferenceBoard.studyPoses(0))
        assertEquals(5, ReferenceBoard.studyPoses(1))
        assertEquals(2, ReferenceBoard.studyPoses(2))
        assertEquals(6, ReferenceBoard.studyPoses(6))
    }
}
