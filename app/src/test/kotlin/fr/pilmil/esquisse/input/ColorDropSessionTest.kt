package fr.pilmil.esquisse.input

import fr.pilmil.esquisse.engine.EsquisseConstants
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class ColorDropSessionTest {
    /** Historique et journal du moteur réduits à l'essentiel : le calque est la suite des étapes appliquées. */
    private class FakeEngine : ColorDropEngine {
        val history = mutableListOf("trait 1", "trait 2")
        private var journal = 10L

        /** Faux : remplissage accepté sans étape (interstice, hors sélection), mais journalisé quand même. */
        var fillWrites = true

        /** Code non nul : remplissage refusé, rien n'est écrit ni journalisé. */
        var refusal = ColorDropEngine.OK

        override fun revision() = journal

        override fun snapshot() = history.joinToString().toByteArray()

        override fun fill(): Int {
            if (refusal != ColorDropEngine.OK) return refusal
            journal++
            if (fillWrites) history.add("remplissage $journal")
            return ColorDropEngine.OK
        }

        override fun undo(): Boolean {
            journal++
            return history.removeLastOrNull() != null
        }

        fun userStroke() {
            journal++
            history.add("trait $journal")
        }
    }

    private val session = ColorDropSession()
    private val engine = FakeEngine()

    @Test
    fun adjustmentsKeepExactlyOneStep() {
        session.fill(engine, KEY, first = true)
        repeat(3) { session.fill(engine, KEY, first = false) }
        assertEquals(3, engine.history.size)
    }

    @Test
    fun adjustAfterUndoDoesNothing() {
        session.fill(engine, KEY, first = true)
        engine.undo()
        assertNull(session.fill(engine, KEY, first = false))
        assertEquals(listOf("trait 1", "trait 2"), engine.history)
    }

    @Test
    fun adjustAfterAnotherOperationDoesNothing() {
        session.fill(engine, KEY, first = true)
        engine.userStroke()
        val before = engine.history.toList()
        assertNull(session.fill(engine, KEY, first = false))
        session.cancel(engine, KEY)
        assertEquals(before, engine.history)
    }

    @Test
    fun fillWithoutStepNeverUndoesPreviousWork() {
        engine.fillWrites = false
        session.fill(engine, KEY, first = true)
        session.fill(engine, KEY, first = false)
        session.cancel(engine, KEY)
        assertEquals(listOf("trait 1", "trait 2"), engine.history)
    }

    @Test
    fun refusedFillNeitherAddsNorUndoesAStep() {
        engine.refusal = EsquisseConstants.ES_ERR_UNSUPPORTED
        assertEquals(EsquisseConstants.ES_ERR_UNSUPPORTED, session.fill(engine, KEY, first = true))
        session.fill(engine, KEY, first = false)
        session.cancel(engine, KEY)
        assertEquals(listOf("trait 1", "trait 2"), engine.history)
    }

    @Test
    fun fillOutsideSelectionThenInsideKeepsPreviousFill() {
        session.fill(engine, KEY, first = true)
        val kept = engine.history.toList()
        engine.fillWrites = false
        session.fill(engine, KEY, first = true)
        engine.fillWrites = true
        session.fill(engine, KEY, first = false)
        assertEquals(kept, engine.history.dropLast(1))
        session.cancel(engine, KEY)
        assertEquals(kept, engine.history)
    }

    @Test
    fun otherDocumentOrLayerClosesSession() {
        session.fill(engine, KEY, first = true)
        val before = engine.history.toList()
        assertNull(session.fill(engine, "autre", first = false))
        assertEquals(before, engine.history)
    }

    @Test
    fun closedSessionDoesNothing() {
        session.fill(engine, KEY, first = true)
        session.close()
        assertNull(session.fill(engine, KEY, first = false))
        assertEquals(3, engine.history.size)
    }

    @Test
    fun latestOnlyKeepsOneInFlightAndTheLastValue() {
        val started = mutableListOf<Int>()
        val done = mutableListOf<() -> Unit>()
        val queue = LatestOnly<Int> { item, finished ->
            started.add(item)
            done.add(finished)
        }
        (1..4).forEach { queue.submit(it) }
        assertEquals(listOf(1), started)
        done[0]()
        assertEquals(listOf(1, 4), started)
        queue.submit(5)
        queue.submit(6, immediate = true)
        done[1]() // fin d'une demande dépassée : ne libère pas la suivante
        queue.submit(7)
        assertEquals(listOf(1, 4, 6), started)
        queue.flush()
        assertEquals(listOf(1, 4, 6, 7), started)
    }

    private companion object {
        const val KEY = "feuillet/1"
    }
}
