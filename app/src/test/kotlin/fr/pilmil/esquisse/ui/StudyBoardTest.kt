package fr.pilmil.esquisse.ui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class StudyBoardTest {
    private val abc = listOf("a", "b", "c")

    @Test
    fun contactSheetShowsOnlyImagesReallyShown() {
        val state = InnovationsHostState()
        state.startStudy(60)
        assertEquals("a", state.showPose(0, abc))

        // « a » retirée pendant la première pose, arrêt avant la deuxième : « b » n'a pas été vue.
        state.endStudy(listOf("b", "c"))

        assertEquals(emptyList<String>(), state.contactImages)
    }

    @Test
    fun removingAnImageDoesNotShiftTheFollowingPoses() {
        val state = InnovationsHostState()
        state.startStudy(60)
        state.showPose(0, abc)

        assertEquals("b", state.showPose(1, listOf("b", "c")))
        assertEquals("c", state.showPose(2, listOf("b", "c")))
        state.endStudy(listOf("b", "c"))

        assertEquals(listOf("b", "c"), state.contactImages)
    }

    // « a » vue puis retirée, et « d » importée sous le même nom de fichier avant la pose suivante.
    @Test
    fun aReusedFileNameIsNotReportedAsSeen() {
        val state = InnovationsHostState()
        state.startStudy(60)
        state.showPose(0, abc)

        state.imageReplaced("a")

        assertEquals("b", state.showPose(1, listOf("b", "c", "a")))
        assertNull(state.showPose(3, listOf("b", "c", "a")))
        state.endStudy(listOf("b", "c", "a"))
        assertEquals(listOf("b"), state.contactImages)
    }

    @Test
    fun aSingleImageStudyHasNoContactSheet() {
        val state = InnovationsHostState()
        state.startStudy(30)

        assertNull(state.showPose(0, listOf("a")))
        state.endStudy(listOf("a"))

        assertEquals(emptyList<String>(), state.contactImages)
    }
}
