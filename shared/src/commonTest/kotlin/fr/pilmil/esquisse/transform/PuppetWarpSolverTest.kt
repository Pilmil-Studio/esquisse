package fr.pilmil.esquisse.transform

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class PuppetWarpSolverTest {
    private val identityGrid = floatArrayOf(
        0f, 0f, 50f, 0f, 100f, 0f,
        0f, 50f, 50f, 50f, 100f, 50f,
        0f, 100f, 50f, 100f, 100f, 100f,
    )

    @Test
    fun zeroPinsIsIdentity() {
        val out = PuppetWarpSolver.solveMesh3x3(identityGrid, emptyList())
        for (i in identityGrid.indices) {
            assertEquals(identityGrid[i], out[i], 1e-4f)
        }
    }

    @Test
    fun singlePinIsPureTranslation() {
        val pins = listOf(PuppetPin(1, srcX = 20f, srcY = 30f, dstX = 35f, dstY = 18f))
        val (x, y) = PuppetWarpSolver.solvePoint(60f, 80f, pins)
        assertEquals(75f, x, 1e-4f)
        assertEquals(68f, y, 1e-4f)
    }

    @Test
    fun twoPinsRotateRigidlyAroundOrigin() {
        val pins = listOf(
            PuppetPin(1, 0f, 0f, 0f, 0f),
            PuppetPin(2, 10f, 0f, 0f, 10f),
        )
        val (x, y) = PuppetWarpSolver.solvePoint(0f, 10f, pins)
        assertEquals(-10f, x, 1e-3f)
        assertEquals(0f, y, 1e-3f)
    }

    @Test
    fun interpolationHitsPinsExactly() {
        val pins = listOf(
            PuppetPin(1, 10f, 20f, 12f, 25f),
            PuppetPin(2, 80f, 20f, 95f, 40f),
            PuppetPin(3, 50f, 90f, 42f, 110f),
        )
        for (pin in pins) {
            val (x, y) = PuppetWarpSolver.solvePoint(pin.srcX, pin.srcY, pins)
            assertEquals(pin.dstX, x, 1e-3f)
            assertEquals(pin.dstY, y, 1e-3f)
        }
    }

    @Test
    fun coincidentSourcePinsFallBackWithoutNaN() {
        val pins = listOf(
            PuppetPin(1, 50f, 50f, 60f, 70f),
            PuppetPin(2, 50f, 50f, 64f, 74f),
        )
        val out = PuppetWarpSolver.solveMesh3x3(identityGrid, pins)
        assertTrue(out.all { it.isFinite() })
    }

    @Test
    fun solveMeshPreservesShapeAndFindNearestHonorsRadius() {
        val pins = listOf(
            PuppetPin(1, 0f, 0f, 10f, 0f),
            PuppetPin(2, 100f, 0f, 110f, 0f),
        )
        val out = PuppetWarpSolver.solveMesh3x3(identityGrid, pins)
        assertEquals(18, out.size)
        assertEquals(10f, out[0], 1e-3f)
        assertEquals(110f, out[4], 1e-3f)
        assertEquals(2, PuppetWarpSolver.findNearestPinId(pins, 108f, 3f, 10f))
        assertEquals(-1, PuppetWarpSolver.findNearestPinId(pins, 50f, 50f, 10f))
    }

    @Test
    fun invertPointRecoversSourceAndAvoidsJumpWhenAddingPin() {
        val translated = listOf(PuppetPin(1, 20f, 30f, 50f, 10f))
        val (sx, sy) = PuppetWarpSolver.invertPoint(90f, 70f, translated)
        assertEquals(60f, sx, 1e-2f)
        assertEquals(90f, sy, 1e-2f)

        val rotated = listOf(
            PuppetPin(1, 0f, 0f, 0f, 0f),
            PuppetPin(2, 10f, 0f, 0f, 10f),
        )
        val (rsx, rsy) = PuppetWarpSolver.invertPoint(-10f, 0f, rotated)
        val (fx, fy) = PuppetWarpSolver.solvePoint(rsx, rsy, rotated)
        assertEquals(-10f, fx, 0.2f)
        assertEquals(0f, fy, 0.2f)

        // Ajouter une épingle à (dstX, dstY) avec son antécédent invertPoint ne déplace pas la grille.
        val added = rotated + PuppetPin(3, rsx, rsy, -10f, 0f)
        val before = PuppetWarpSolver.solveMesh3x3(identityGrid, rotated)
        val after = PuppetWarpSolver.solveMesh3x3(identityGrid, added)
        for (i in before.indices) {
            assertEquals(before[i], after[i], 0.5f)
        }
    }
}
