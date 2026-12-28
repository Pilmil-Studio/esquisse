package fr.pilmil.esquisse.ui

import fr.pilmil.esquisse.innovations.BlindRadialHitTest
import fr.pilmil.esquisse.input.ViewTransform
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class InnovationsUiStateTest {

    @Test
    fun proportionLinesFollowTheSheetNotTheScreen() {
        val zoomed = ViewTransform(zoom = 2f, panX = 100f, panY = 50f)
        val lines = proportionLines(ProportionGridMode.THIRDS, zoomed, mirror = false, canvasW = 300, canvasH = 600, screenW = 1000f)
        assertEquals(4, lines.size)
        val expected = zoomed.canvasToScreen(100f, 0f)
        assertEquals(expected.x, lines[0].first.x, 0.01f)
        assertEquals(expected.y, lines[0].first.y, 0.01f)

        val mirrored = proportionLines(ProportionGridMode.THIRDS, zoomed, mirror = true, canvasW = 300, canvasH = 600, screenW = 1000f)
        assertEquals(1000f - expected.x, mirrored[0].first.x, 0.01f)
        assertTrue(proportionLines(ProportionGridMode.NONE, zoomed, false, 300, 600, 1000f).isEmpty())
    }

    @Test
    fun radialCellSitsInTheDirectionThatSelectsIt() {
        val found = mutableSetOf<Int>()
        RADIAL_CELLS.forEachIndexed { row, cells ->
            cells.forEachIndexed { col, sector ->
                val resolved = BlindRadialHitTest.resolveSector((col - 1) * 100f, (row - 1) * 100f)
                assertEquals("case $row,$col", sector ?: -1, resolved)
                sector?.let { found += it }
            }
        }
        assertEquals((0..7).toSet(), found)
    }

    @Test
    fun studyRunsEveryPoseForItsFullDuration() {
        var progress: StudyProgress? = StudyProgress(0, 30)
        var seconds = 0
        while (progress != null) {
            progress = progress.tick(totalPoses = 5, secondsPerPose = 30)
            seconds += 1
        }
        assertEquals(150, seconds)
        assertNull(StudyProgress(4, 12).nextPose(totalPoses = 5, secondsPerPose = 30))
    }

    @Test
    fun screenReaderHearsAFewMilestonesPerPose() {
        val spoken = (60 downTo 1).map { StudyProgress(0, it).announcedSec(60) }.distinct()
        assertEquals(listOf(60, 30, 10), spoken)
    }
}
