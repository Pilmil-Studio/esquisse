package fr.pilmil.esquisse.input

import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.RawSampleBuffer
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.Random

class DisplayResamplerTest {

    private val stride = EsquisseConstants.SAMPLE_FLOAT_STRIDE

    private fun RawSampleBuffer.x(i: Int): Float = floats[i * stride]
    private fun RawSampleBuffer.y(i: Int): Float = floats[i * stride + 1]
    private fun RawSampleBuffer.pressure(i: Int): Float = floats[i * stride + 2]
    private fun RawSampleBuffer.t(i: Int): Double = timestamps[i]

    private fun DisplayResampler.push(x: Float, y: Float, t: Double, pressure: Float = -1f) =
        pushOne(x, y, t, pressure, -1f, 0f, 0f)

    private fun DisplayResampler.start(x: Float, y: Float, t: Double, pressure: Float = -1f) =
        begin(x, y, t, pressure, -1f, 0f, 0f)

    private fun percentile(sorted: List<Double>, p: Double): Double =
        sorted[((sorted.size - 1) * p).toInt()]

    /**
     * Doigt à vitesse constante (x = v * t), capteur de période [periodMs] avec gigue de timestamp, images à 60 Hz.
     * Android ne livre à l'image que les échantillons de temps <= image - [cutMs] (+ gigue de coupe).
     * Renvoie le rapport p90 / p10 de l'avancée par image de la dernière position envoyée au moteur.
     */
    private fun runScenario(
        periodMs: Double,
        jitterMs: Double,
        cutMs: Double,
        cutJitterMs: Double,
        resample: Boolean,
        seed: Long,
        emittedTimes: MutableList<Double>? = null,
    ): Double {
        val v = 1.5f
        val rnd = Random(seed)
        val frameMs = 1000.0 / 60.0
        val r = DisplayResampler()
        val sampleTimes = ArrayList<Double>()
        var n = 1
        while (n * periodMs < 6000.0) {
            sampleTimes.add(n * periodMs + (rnd.nextDouble() * 2 - 1) * jitterMs)
            n++
        }
        r.start(0f, 0f, 0.0)
        emittedTimes?.add(0.0)

        val delivered = RawSampleBuffer(64)
        val out = RawSampleBuffer(64)
        var next = 0
        var lastX = 0f
        var prevFrameX = Float.NaN
        val deltas = ArrayList<Double>()
        for (k in 1..300) {
            val f = 10.0 + k * frameMs
            val cut = f - cutMs + (rnd.nextDouble() * 2 - 1) * cutJitterMs
            delivered.clear()
            while (next < sampleTimes.size && sampleTimes[next] <= cut) {
                val t = sampleTimes[next]
                delivered.add((v * t).toFloat(), 0f, t, -1f, -1f, 0f, 0f)
                next++
            }
            if (resample) {
                r.push(delivered)
                out.clear()
                r.drain(f, out)
                for (i in 0 until out.count) emittedTimes?.add(out.t(i))
                if (out.count > 0) lastX = out.x(out.count - 1)
            } else if (delivered.count > 0) {
                lastX = delivered.x(delivered.count - 1)
            }
            if (k > 20) {
                if (!prevFrameX.isNaN()) deltas.add((lastX - prevFrameX).toDouble())
            }
            prevFrameX = lastX
        }
        deltas.sort()
        val p10 = percentile(deltas, 0.10)
        val p90 = percentile(deltas, 0.90)
        assertTrue("avancée nulle (p10 = $p10)", p10 > 0.0)
        return p90 / p10
    }

    @Test
    fun steadyAdvanceAt120HzWithJitterAndLateCut() {
        val ratio = runScenario(1000.0 / 120.0, 2.0, 5.0, 0.0, resample = true, seed = 1)
        assertTrue("p90/p10 = $ratio", ratio <= 1.4)
    }

    @Test
    fun withoutResamplingThe100HzAdvanceIsIrregular() {
        // Témoin du scénario 100 Hz : 1 ou 2 échantillons livrés par image, la pointe avance par à-coups.
        val ratio = runScenario(10.0, 1.0, 5.0, 3.0, resample = false, seed = 2)
        assertTrue("p90/p10 = $ratio", ratio > 1.3)
    }

    @Test
    fun steadyAdvanceAt100Hz() {
        val ratio = runScenario(10.0, 1.0, 5.0, 3.0, resample = true, seed = 2)
        assertTrue("p90/p10 = $ratio", ratio <= 1.4)
    }

    @Test
    fun steadyAdvanceAt90Hz() {
        val ratio = runScenario(1000.0 / 90.0, 1.0, 5.0, 3.0, resample = true, seed = 3)
        assertTrue("p90/p10 = $ratio", ratio <= 1.4)
    }

    @Test
    fun steadyAdvanceAt60Hz() {
        val ratio = runScenario(1000.0 / 60.0, 1.0, 5.0, 3.0, resample = true, seed = 4)
        assertTrue("p90/p10 = $ratio", ratio <= 1.4)
    }

    /** Une image toutes les 1000/60 ms, un réel livré par image avec l'âge [ageMs] ; renvoie le nombre d'images jouées. */
    private fun feedAges(r: DisplayResampler, ageMs: Double, frames: Int, startFrame: Double = 100.0) {
        val out = RawSampleBuffer(64)
        for (k in 0 until frames) {
            val f = startFrame + k * 1000.0 / 60.0
            r.push(k.toFloat(), 0f, f - ageMs)
            r.drain(f, out)
            out.clear()
        }
    }

    @Test
    fun delayFollowsTheAgeOfTheNewestRealSample() {
        val r = DisplayResampler()
        r.start(0f, 0f, 0.0)
        feedAges(r, 12.0, 10)
        assertEquals(13.0, r.delayMs, 0.01) // p90 des âges (12) + 1 ms
        // La livraison s'améliore : les anciens âges sortent de la fenêtre de 30.
        feedAges(r, 4.0, 40, startFrame = 1000.0)
        assertEquals(6.0, r.delayMs, 1e-9) // 4 + 1 = 5, borné à 6
    }

    @Test
    fun delayUsesNinetiethPercentileOfAges() {
        val r = DisplayResampler()
        r.start(0f, 0f, 0.0)
        val out = RawSampleBuffer(64)
        // 30 âges : 27 à 8 ms et 3 à 20 ms. Le 90e centile (rang 27) reste à 8 ms : un âge isolé ne compte pas.
        for (k in 0 until 30) {
            val f = 100.0 + k * 16.0
            r.push(k.toFloat(), 0f, f - (if (k % 10 == 9) 20.0 else 8.0))
            r.drain(f, out)
            out.clear()
        }
        assertEquals(9.0, r.delayMs, 0.01)
    }

    @Test
    fun delayIsBoundedWhateverTheAges() {
        val r = DisplayResampler()
        r.start(0f, 0f, 0.0)
        feedAges(r, 80.0, 40)
        assertEquals(30.0, r.delayMs, 1e-9)
        r.start(0f, 0f, 0.0)
        feedAges(r, 1.0, 40)
        assertEquals(6.0, r.delayMs, 1e-9)
    }

    @Test
    fun delayStartsOnTheIntervalFormulaUntilFiveAgesAreKnown() {
        val r = DisplayResampler()
        r.start(0f, 0f, 0.0)
        val out = RawSampleBuffer(64)
        // Intervalles de 8 ms : ancienne formule 1,25 x 8 = 10 ; âges de 25 ms, ignorés tant qu'il y en a moins de 5.
        for (k in 1..4) {
            val t = k * 8.0
            r.push(k.toFloat(), 0f, t)
            r.drain(t + 25.0, out)
            out.clear()
        }
        assertEquals(10.0, r.delayMs, 1e-9)
        r.push(5f, 0f, 40.0)
        r.drain(65.0, out) // 5e âge
        assertEquals(26.0, r.delayMs, 1e-9)
    }

    @Test
    fun drainWithoutNewRealSampleAddsNoAge() {
        val r = DisplayResampler()
        r.start(0f, 0f, 0.0)
        val out = RawSampleBuffer(64)
        r.push(1f, 0f, 8.0)
        for (k in 0 until 20) {
            r.drain(100.0 + k * 16.0, out) // aucun réel nouveau après le premier : un seul âge
            out.clear()
        }
        assertEquals(10.0, r.delayMs, 1e-9) // moins de 5 âges : formule de départ
    }

    @Test
    fun beginForgetsTheAges() {
        val r = DisplayResampler()
        r.start(0f, 0f, 0.0)
        feedAges(r, 20.0, 10)
        assertEquals(21.0, r.delayMs, 0.01)
        r.start(0f, 0f, 5000.0)
        assertEquals(10.0, r.delayMs, 1e-9)
    }

    @Test
    fun steadyAdvanceAt120HzWithDeliveryJitter() {
        for (seed in 10L..14L) {
            val ratio = runScenario(1000.0 / 120.0, 1.0, 5.0, 3.0, resample = true, seed = seed)
            assertTrue("seed $seed : p90/p10 = $ratio", ratio <= 1.4)
        }
    }

    @Test
    fun steadyAdvanceWithLateDeliveryShiftedBy12Ms() {
        // Livraison décalée : d suit l'âge et la pointe reste régulière.
        for (period in doubleArrayOf(1000.0 / 120.0, 10.0, 1000.0 / 90.0)) {
            val ratio = runScenario(period, 1.0, 12.0, 2.0, resample = true, seed = 21)
            assertTrue("période $period : p90/p10 = $ratio", ratio <= 1.4)
        }
    }

    @Test
    fun emittedTimesAreStrictlyIncreasing() {
        val times = ArrayList<Double>()
        runScenario(1000.0 / 120.0, 2.0, 5.0, 3.0, resample = true, seed = 5, emittedTimes = times)
        assertTrue(times.size > 100)
        for (i in 1 until times.size) {
            assertTrue("t[$i] = ${times[i]} <= ${times[i - 1]}", times[i] > times[i - 1])
        }
    }

    @Test
    fun firstSampleIsNotResentAndNothingIsEmittedBeforeTheDelay() {
        val r = DisplayResampler()
        val out = RawSampleBuffer(16)
        r.start(5f, 5f, 100.0)
        // Le premier échantillon est parti avec le début de trait : le revoir ne produit rien.
        r.push(5f, 5f, 100.0)
        r.drain(500.0, out)
        assertEquals(0, out.count)
        // Le suivant attend T_aff = image - 10 ms.
        r.push(6f, 5f, 108.0)
        r.drain(110.0, out)
        assertEquals(0, out.count)
        r.drain(130.0, out)
        assertEquals(1, out.count)
        assertEquals(108.0, out.t(0), 1e-9)
    }

    @Test
    fun liftFlushesEverythingInOrderWithoutSyntheticSample() {
        val r = DisplayResampler()
        val out = RawSampleBuffer(16)
        r.start(0f, 0f, 0.0)
        for (i in 1..5) r.push(i.toFloat(), 0f, i * 8.0)
        r.drain(30.0, out) // T_aff = 20 : réels 8 et 16, synthétique à 20
        assertEquals(3, out.count)
        out.clear()
        r.flush(out)
        assertEquals(3, out.count)
        assertEquals(24.0, out.t(0), 1e-9)
        assertEquals(32.0, out.t(1), 1e-9)
        assertEquals(40.0, out.t(2), 1e-9)
        assertEquals(3f, out.x(0), 1e-6f)
        assertEquals(5f, out.x(2), 1e-6f)
        assertEquals(0, r.pendingCount)
        out.clear()
        r.drain(1000.0, out)
        assertEquals(0, out.count)
    }

    @Test
    fun nothingIsInventedBeyondTheLastRealSample() {
        val r = DisplayResampler()
        val out = RawSampleBuffer(64)
        r.start(0f, 0f, 0.0)
        // Points sur la droite x = 1,25 t.
        r.push(10f, 0f, 8.0)
        r.push(20f, 0f, 16.0)
        r.push(30f, 0f, 24.0)
        var frame = 20.0
        var countWhenLastRealSent = -1
        while (frame < 2000.0) {
            r.drain(frame, out)
            if (countWhenLastRealSent < 0 && out.count > 0 && out.t(out.count - 1) == 24.0) {
                countWhenLastRealSent = out.count
            }
            frame += 1000.0 / 60.0
        }
        // Le dernier réel est atteint, et plus rien n'est émis après (ni extrapolation, ni répétition).
        assertTrue(countWhenLastRealSent > 0)
        assertEquals(countWhenLastRealSent, out.count)
        assertEquals(24.0, out.t(out.count - 1), 1e-9)
        assertEquals(30f, out.x(out.count - 1), 1e-5f)
        for (i in 0 until out.count) {
            assertTrue(out.t(i) <= 24.0)
            assertEquals(1.25 * out.t(i), out.x(i).toDouble(), 1e-4)
        }
    }

    @Test
    fun syntheticSampleIsInterpolatedStrictlyBetweenNeighbours() {
        val r = DisplayResampler()
        val out = RawSampleBuffer(16)
        r.begin(0f, 0f, 0.0, 0.2f, -1f, 0f, 1f)
        r.pushOne(10f, 20f, 10.0, 0.6f, -1f, 0.5f, 2f)
        // d = 10 (moins de 3 intervalles) : image 15 -> T_aff = 5, au milieu du segment.
        r.drain(15.0, out)
        assertEquals(1, out.count)
        assertEquals(5.0, out.t(0), 1e-9)
        assertEquals(5f, out.x(0), 1e-5f)
        assertEquals(10f, out.y(0), 1e-5f)
        assertEquals(0.4f, out.pressure(0), 1e-5f)
        assertEquals(0.25f, out.floats[4], 1e-5f)
        assertEquals(1.5f, out.floats[5], 1e-5f)
        assertEquals(-1f, out.floats[3], 0f)
        // Même T_aff une seconde fois : rien de plus. Image suivante : nouveau point sur le même segment.
        out.clear()
        r.drain(15.0, out)
        assertEquals(0, out.count)
        r.drain(18.0, out)
        assertEquals(1, out.count)
        assertEquals(8.0, out.t(0), 1e-9)
        assertEquals(8f, out.x(0), 1e-5f)
        // Un échantillon réel tombant exactement sur T_aff est émis tel quel, sans doublon synthétique.
        out.clear()
        r.drain(20.0, out)
        assertEquals(1, out.count)
        assertEquals(10.0, out.t(0), 1e-9)
        assertEquals(10f, out.x(0), 1e-5f)
    }

    @Test
    fun staleOrDuplicateSamplesAreIgnored() {
        val r = DisplayResampler()
        val out = RawSampleBuffer(16)
        r.start(0f, 0f, 100.0)
        r.push(1f, 0f, 110.0)
        r.push(2f, 0f, 110.0)
        r.push(3f, 0f, 105.0)
        r.push(4f, 0f, 90.0)
        assertEquals(1, r.pendingCount)
        r.push(5f, 0f, 120.0)
        r.flush(out)
        assertEquals(2, out.count)
        assertEquals(1f, out.x(0), 1e-6f)
        assertEquals(5f, out.x(1), 1e-6f)
    }

    @Test
    fun delayIsAdaptiveAndBounded() {
        val r = DisplayResampler()
        r.start(0f, 0f, 0.0)
        assertEquals(10.0, r.delayMs, 1e-9)
        // Peu d'intervalles connus : valeur de départ.
        r.push(1f, 0f, 8.0)
        r.push(2f, 0f, 16.0)
        assertEquals(10.0, r.delayMs, 1e-9)
        r.push(3f, 0f, 24.0)
        assertEquals(10.0, r.delayMs, 1e-9) // 1,25 x 8
        r.start(0f, 0f, 0.0)
        for (i in 1..10) r.push(i.toFloat(), 0f, i * 4.0)
        assertEquals(6.0, r.delayMs, 1e-9) // 1,25 x 4 = 5, borné à 6
        r.start(0f, 0f, 0.0)
        for (i in 1..10) r.push(i.toFloat(), 0f, i * 40.0)
        assertEquals(30.0, r.delayMs, 1e-9) // 1,25 x 40 = 50, borné à 30
        // Médiane : quelques pauses isolées ne la déplacent pas.
        r.start(0f, 0f, 0.0)
        var t = 0.0
        for (i in 1..12) {
            t += if (i % 6 == 0) 300.0 else 12.0
            r.push(i.toFloat(), 0f, t)
        }
        assertEquals(15.0, r.delayMs, 1e-9) // 1,25 x 12
    }

    @Test
    fun overflowSendsEverythingThatSpillsInOrder() {
        val r = DisplayResampler(capacity = 8)
        val out = RawSampleBuffer(16)
        r.start(0f, 0f, 0.0)
        for (i in 1..20) r.push(i.toFloat(), 0f, i * 8.0)
        assertEquals(20, r.pendingCount)
        r.flush(out)
        assertEquals(20, out.count)
        for (i in 0 until 20) {
            assertEquals((i + 1) * 8.0, out.t(i), 1e-9)
            assertEquals((i + 1).toFloat(), out.x(i), 1e-6f)
        }
        assertEquals(0, r.pendingCount)
    }

    @Test
    fun holdSampleRepeatsLastPointOnceWithoutDuplicates() {
        val r = DisplayResampler()
        val out = RawSampleBuffer(16)
        r.start(0f, 0f, 0.0)
        r.push(10f, 20f, 8.0)
        // Tampon non vide : pas de battement.
        assertFalse(r.holdSample(100.0, out))
        r.drain(100.0, out)
        assertEquals(1, out.count)
        out.clear()
        // Tampon vide, doigt immobile depuis longtemps : un seul point répété, à T_aff = image - d.
        assertTrue(r.holdSample(120.0, out))
        assertEquals(1, out.count)
        assertEquals(110.0, out.t(0), 1e-9)
        assertEquals(10f, out.x(0), 1e-6f)
        assertEquals(20f, out.y(0), 1e-6f)
        // Même image, ou image trop proche : rien de plus.
        assertFalse(r.holdSample(120.0, out))
        assertFalse(r.holdSample(125.0, out))
        assertEquals(1, out.count)
        // Image suivante : le point répété se poursuit, avec un temps strictement croissant.
        assertTrue(r.holdSample(140.0, out))
        assertTrue(out.t(1) > out.t(0))
        // Un échantillon réel déjà couvert par le battement est ignoré (pas de retour en arrière ni de doublon).
        r.push(11f, 20f, 125.0)
        assertEquals(0, r.pendingCount)
        // Le doigt repart : le nouvel échantillon passe, après le battement.
        r.push(30f, 20f, 160.0)
        out.clear()
        r.drain(200.0, out)
        assertEquals(1, out.count)
        assertEquals(160.0, out.t(0), 1e-9)
    }

    @Test
    fun resetForgetsTheStroke() {
        val r = DisplayResampler()
        val out = RawSampleBuffer(16)
        r.start(0f, 0f, 0.0)
        r.push(1f, 0f, 8.0)
        r.reset()
        assertEquals(0, r.pendingCount)
        r.push(2f, 0f, 16.0) // sans début de trait : ignoré
        r.drain(100.0, out)
        r.flush(out)
        assertFalse(r.holdSample(100.0, out))
        assertEquals(0, out.count)
        assertEquals(0, r.pendingCount)
    }
}
