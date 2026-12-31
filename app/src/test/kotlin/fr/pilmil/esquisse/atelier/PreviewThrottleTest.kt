package fr.pilmil.esquisse.atelier

import org.junit.Assert.assertEquals
import org.junit.Test

class PreviewThrottleTest {
    private var now = 1000L
    private val later = ArrayList<Pair<Long, () -> Unit>>()
    private val running = ArrayList<() -> Unit>()
    private var sent = 0

    private val throttle = PreviewThrottle(
        minIntervalMs = 16,
        now = { now },
        schedule = { delay, action -> later.add(delay to action) },
        run = { done ->
            sent++
            running.add(done)
        },
    )

    @Test
    fun onlyOneComputationIsQueuedAtATime() {
        repeat(5) { throttle.request() }
        assertEquals(1, sent)
        now += 40
        running.removeAt(0).invoke()
        assertEquals("les demandes arrivées entre-temps font un seul envoi", 2, sent)
        now += 40
        running.removeAt(0).invoke()
        assertEquals(2, sent)
    }

    @Test
    fun aFastEngineIsStillLimitedByTheInterval() {
        throttle.request()
        now += 3
        throttle.request()
        running.removeAt(0).invoke()
        assertEquals(1, sent)
        assertEquals(13L, later.single().first)
        now += 13
        later.removeAt(0).second.invoke()
        assertEquals(2, sent)
    }

    @Test
    fun nothingLeavesAfterTheToolIsClosed() {
        throttle.request()
        now += 3
        throttle.request()
        running.removeAt(0).invoke()
        throttle.close()
        now += 40
        later.removeAt(0).second.invoke()
        throttle.request()
        assertEquals("ni le rappel différé ni un glissement en cours ne relancent l'aperçu", 1, sent)
    }

    @Test
    fun resetForgetsThePendingWorkAndALostCompletion() {
        throttle.request()
        throttle.request()
        throttle.reset()
        now += 40
        running.removeAt(0).invoke()
        assertEquals("fin d'un geste abandonné : rien à renvoyer", 1, sent)
        throttle.request()
        assertEquals(2, sent)
    }
}
