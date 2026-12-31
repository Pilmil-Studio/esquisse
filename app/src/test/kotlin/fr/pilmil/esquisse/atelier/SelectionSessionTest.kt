package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.SelectionEngine
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class SelectionSessionTest {
    private val engine = FakeEngine()
    private val session = SelectionSession()

    @Test
    fun wandPublishesItsBoundsAndIsMarkedApproximate() {
        engine.wandOutline = square(10f, 20f, 30f)

        assertEquals(0, session.magicWand(engine, 15f, 25f, 0.1f, REPLACE))

        val state = session.state(engine)
        assertFalse(state.whole)
        assertFalse(state.exactContour)
        assertEquals(SelectionBounds(10f, 20f, 30f, 30f), state.bounds)
        assertArrayEquals(square(10f, 20f, 30f), state.polygons.single().xy, 0f)
    }

    @Test
    fun wandInAddModeGrowsTheBox() {
        session.lasso(engine, square(0f, 0f, 10f), REPLACE)
        engine.wandOutline = square(50f, 50f, 10f)
        session.magicWand(engine, 55f, 55f, 0.1f, ADD)

        assertEquals(SelectionBounds(0f, 0f, 60f, 60f), session.state(engine).bounds)
    }

    @Test
    fun refusedWandChangesNothing() {
        session.lasso(engine, square(0f, 0f, 10f), REPLACE)
        engine.wandOutline = null

        assertTrue(session.magicWand(engine, 1f, 1f, 0.1f, REPLACE) < 0)

        assertTrue(session.state(engine).exactContour)
        assertEquals(SelectionBounds(0f, 0f, 10f, 10f), session.state(engine).bounds)
    }

    @Test
    fun subtractingWithTheWandFromNothingLeavesNoSelection() {
        engine.wandOutline = square(0f, 0f, 10f)
        session.magicWand(engine, 1f, 1f, 0.1f, SUBTRACT)

        assertTrue(session.state(engine).whole)
        assertTrue(session.canRestore)
    }

    @Test
    fun aNewLassoIsExactAgainAndForgetsTheShapeSettings() {
        engine.wandOutline = square(0f, 0f, 10f)
        session.magicWand(engine, 1f, 1f, 0.1f, REPLACE)
        session.feather(engine, 8f)
        session.expandBy(engine, 4f)

        session.lasso(engine, square(5f, 5f, 20f), REPLACE)

        val state = session.state(engine)
        assertTrue(state.exactContour)
        assertEquals(0f, state.featherPx, 0f)
        assertEquals(0f, state.expandPx, 0f)
        assertEquals(engine.selection.feather, state.featherPx, 0f)
        assertEquals(engine.selection.expand, state.expandPx, 0f)
    }

    @Test
    fun expandAccumulatesWithinTheEngineLimitAndMovesTheBox() {
        session.lasso(engine, square(40f, 40f, 20f), REPLACE)
        repeat(3) { session.expandBy(engine, 4f) }

        assertEquals(12f, engine.selection.expand, 0f)
        assertEquals(SelectionBounds(28f, 28f, 44f, 44f), session.state(engine).bounds)
        repeat(3) { session.expandBy(engine, 4f) }
        assertEquals(20f, engine.selection.expand, 0f)
        repeat(8) { session.expandBy(engine, -4f) }
        assertEquals(-12f, session.state(engine).expandPx, 0f)
        assertNull(session.state(engine).bounds)
    }

    @Test
    fun featherWithoutSelectionStaysAtZero() {
        session.feather(engine, 8f)
        session.expandBy(engine, 4f)

        val state = session.state(engine)
        assertEquals(0f, state.featherPx, 0f)
        assertEquals(0f, state.expandPx, 0f)
        assertNull(state.bounds)
    }

    @Test
    fun invertAndClearFollowTheEngine() {
        session.lasso(engine, square(10f, 10f, 10f), REPLACE)
        session.feather(engine, 8f)
        session.invert(engine)

        assertTrue(session.state(engine).inverted)
        assertEquals(SelectionBounds(0f, 0f, 100f, 100f), session.state(engine).bounds)

        session.clear(engine)
        val state = session.state(engine)
        assertTrue(state.whole)
        assertEquals(0f, state.featherPx, 0f)
        assertNull(state.bounds)
    }

    @Test
    fun isolatedLassoRestoresTheSelectionExactly() {
        session.lasso(engine, square(0f, 0f, 50f), REPLACE)
        session.lasso(engine, square(10f, 10f, 10f), SUBTRACT)
        session.invert(engine)
        session.lasso(engine, square(70f, 70f, 10f), SUBTRACT)
        session.feather(engine, 8f)
        session.expandBy(engine, -4f)
        val before = engine.selection.copy()
        val contour = square(30f, 30f, 5f)
        var during: Selection? = null

        val result = session.isolated(engine, contour) {
            during = engine.selection.copy()
            it.selectionErase()
        }

        assertEquals(IsolatedResult.Done(0, restored = true), result)
        assertEquals(Selection(whole = false, polygons = listOf(contour.toList() to false)), during)
        assertEquals(before, engine.selection)
        assertEquals(1, engine.erased)
    }

    @Test
    fun isolatedLassoWithoutSelectionLeavesNone() {
        assertEquals(IsolatedResult.Done(0, restored = true), session.isolated(engine, square(0f, 0f, 9f)) { 0 })
        assertEquals(Selection(), engine.selection)
        assertTrue(session.state(engine).whole)
    }

    @Test
    fun failedOperationStillRestoresTheSelection() {
        session.lasso(engine, square(0f, 0f, 50f), REPLACE)
        val before = engine.selection.copy()

        val result = session.isolated(engine, square(1f, 1f, 9f)) { EsquisseConstants.ES_ERR_STATE }

        assertEquals(IsolatedResult.Done(EsquisseConstants.ES_ERR_STATE, restored = true), result)
        assertEquals(before, engine.selection)
    }

    @Test
    fun wandSelectionIsNeverSacrificedToAnIsolatedLasso() {
        engine.wandOutline = square(0f, 0f, 10f)
        session.magicWand(engine, 1f, 1f, 0.1f, REPLACE)
        val before = engine.selection.copy()
        var ran = false

        val result = session.isolated(engine, square(30f, 30f, 9f)) {
            ran = true
            0
        }

        assertEquals(IsolatedResult.Refused, result)
        assertFalse(ran)
        assertEquals(before, engine.selection)
    }

    @Test
    fun transformedSelectionKeepsItsShapeSettings() {
        session.lasso(engine, square(0f, 0f, 10f), REPLACE)
        session.feather(engine, 8f)

        assertTrue(session.follow(engine, floatArrayOf(1f, 0f, 0f, 1f, 20f, 30f)))

        assertEquals(SelectionBounds(20f, 30f, 10f, 10f), session.state(engine).bounds)
        assertEquals(8f, engine.selection.feather, 0f)
    }

    @Test
    fun wandSelectionIsClearedRatherThanLeftBehindAMove() {
        engine.wandOutline = square(0f, 0f, 10f)
        session.magicWand(engine, 1f, 1f, 0.1f, REPLACE)

        assertFalse(session.follow(engine, floatArrayOf(1f, 0f, 0f, 1f, 20f, 30f)))

        assertTrue(session.state(engine).whole)
        assertEquals(Selection(), engine.selection)
    }

    private fun square(x: Float, y: Float, side: Float) = floatArrayOf(x, y, x + side, y, x + side, y + side, x, y + side)

    private data class Selection(
        val whole: Boolean = true,
        val invert: Boolean = false,
        val polygons: List<Pair<List<Float>, Boolean>> = emptyList(),
        val feather: Float = 0f,
        val expand: Float = 0f,
    )

    /** Mêmes règles que `EngineSelection.cpp` sur la description de la sélection. */
    private class FakeEngine : SelectionEngine {
        override val canvasWidth = 100
        override val canvasHeight = 100
        var selection = Selection()
        var wandOutline: FloatArray? = null
        var alphaOutline: FloatArray? = null
        var erased = 0

        override fun selectionLasso(xy: FloatArray, nPoints: Int, mode: Int): Int {
            val s = selection
            selection = when {
                mode == SUBTRACT && s.whole -> s
                mode == REPLACE || s.whole -> Selection(whole = false, polygons = listOf(xy.toList() to false))
                else -> s.copy(polygons = s.polygons + (xy.toList() to ((mode == ADD) == s.invert)))
            }
            return 0
        }

        override fun selectionMagicWand(
            cx: Float, cy: Float, tolerance: Float, gapPx: Int, referenceAll: Boolean, mode: Int,
        ): Int = wandOutline?.let { selectionLasso(it, it.size / 2, mode) } ?: EsquisseConstants.ES_ERR_STATE

        override fun selectionFromLayerAlpha(layerId: Int, mode: Int): Int =
            alphaOutline?.let { selectionLasso(it, it.size / 2, mode) } ?: EsquisseConstants.ES_ERR_STATE

        override fun selectionFeather(radiusPx: Float): Int {
            if (!selection.whole) selection = selection.copy(feather = radiusPx)
            return 0
        }

        override fun selectionExpand(deltaPx: Float): Int {
            if (!selection.whole) selection = selection.copy(expand = deltaPx.coerceIn(-20f, 20f))
            return 0
        }

        override fun selectionAll(): Int {
            selection = Selection(whole = false, invert = true)
            return 0
        }

        override fun selectionInvert(): Int {
            selection = if (selection.whole) Selection(whole = false) else selection.copy(invert = !selection.invert)
            return 0
        }

        override fun selectionClear(): Int {
            selection = Selection()
            return 0
        }

        override fun selectionBounds(out: FloatArray): Boolean {
            if (selection.whole) return false
            val added = selection.polygons.filterNot { it.second }.flatMap { it.first.chunked(2) }
            val box = when {
                selection.invert -> listOf(0f, 0f, 100f, 100f)
                added.isEmpty() -> return false
                else -> listOf(added.minOf { it[0] }, added.minOf { it[1] }, added.maxOf { it[0] }, added.maxOf { it[1] })
            }
            out[0] = box[0]
            out[1] = box[1]
            out[2] = box[2] - box[0]
            out[3] = box[3] - box[1]
            return true
        }

        override fun selectionErase(): Int {
            erased++
            return 0
        }

        override fun fillGradient(
            x0: Float, y0: Float, x1: Float, y1: Float, color0: Int, color1: Int, type: Int,
        ): Int = 0
    }

    @Test
    fun fromLayerAlphaUpdatesBoundsAndMarksContourNonExact() {
        val e = FakeEngine()
        val s = SelectionSession()
        e.alphaOutline = floatArrayOf(10f, 20f, 50f, 20f, 50f, 70f, 10f, 70f)
        assertEquals(0, s.fromLayerAlpha(e, layerId = 2, mode = REPLACE))
        val st = s.state(e)
        assertFalse(st.whole)
        assertFalse(st.exactContour)
        assertFalse(s.canRestore)
        assertEquals(SelectionBounds(10f, 20f, 40f, 50f), st.bounds)
    }

    @Test
    fun fromLayerAlphaOnEmptyLayerReturnsErrorWithoutMutatingState() {
        val e = FakeEngine()
        val s = SelectionSession()
        e.alphaOutline = null
        assertEquals(EsquisseConstants.ES_ERR_STATE, s.fromLayerAlpha(e, layerId = 2, mode = REPLACE))
        assertTrue(s.state(e).whole)
        assertTrue(s.canRestore)
    }

    private companion object {
        const val REPLACE = EsquisseConstants.SELECTION_REPLACE
        const val ADD = EsquisseConstants.SELECTION_ADD
        const val SUBTRACT = EsquisseConstants.SELECTION_SUBTRACT
    }
}
