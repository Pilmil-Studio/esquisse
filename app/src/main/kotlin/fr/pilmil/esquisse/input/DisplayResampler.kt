package fr.pilmil.esquisse.input

import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.RawSampleBuffer

/**
 * Rééchantillonne les échantillons tactiles au rythme de l'affichage.
 *
 * Android livre 0, 1, 2 ou 3 échantillons par image (gigue, coupe avant l'image, capteur non synchronisé avec
 * l'écran) : si on les envoie au moteur à la réception, la pointe affichée recopie cette irrégularité. Ici les
 * échantillons réels sont mis en tampon ; à chaque image, [drain] émet ceux de temps <= `T_aff = frameTime - d`,
 * plus un échantillon synthétique interpolé à `T_aff` s'il tombe strictement entre deux échantillons réels.
 * La pointe avance donc proportionnellement au temps écoulé entre deux images.
 *
 * `d` = 90e centile des 30 derniers âges + 1 ms, borné à [[MIN_DELAY_MS], [MAX_DELAY_MS]]. L'âge est mesuré à chaque
 * [drain] qui suit l'arrivée d'au moins un échantillon réel nouveau : `age = frameMs - temps du plus récent réel connu`.
 * Pourquoi : pour interpoler il faut `T_aff <= temps du plus récent réel livré` ; l'âge de ce réel au moment de
 * l'image (délai de livraison Android + phase du capteur par rapport à l'image) est exactement la grandeur que `d`
 * doit couvrir, quelle que soit la fréquence du capteur (une formule en 1,25 x intervalle ne la couvre pas à 120 Hz).
 * Tant que moins de [MIN_AGES] âges sont connus : ancienne formule (1,25 x médiane glissante des intervalles entre
 * réels, [DEFAULT_DELAY_MS] tant que [MIN_INTERVALS] intervalles ne sont pas connus), bornée pareil.
 *
 * Aucune extrapolation : sans échantillon nouveau, rien n'est inventé (seul [holdSample] répète le dernier point).
 * Les temps émis sont strictement croissants. Un échantillon réel de temps <= au dernier temps accepté est ignoré.
 * Le premier échantillon du trait part avec le début de trait ([begin]), sans passer par le tampon.
 *
 * Classe sans allocation après construction ; un seul thread (thread UI).
 */
class DisplayResampler(private val capacity: Int = DEFAULT_CAPACITY) {

    private val floats = FloatArray(capacity * STRIDE)
    private val times = DoubleArray(capacity)
    private var head = 0
    private var size = 0

    /** Échantillons réels débordés du tampon circulaire, émis en premier au prochain [drain] / [flush]. */
    private val spill = RawSampleBuffer(16)

    // Dernier échantillon réel (ou battement) émis : voisin de gauche de l'interpolation.
    private val prev = FloatArray(STRIDE)
    private var prevT = 0.0
    private var lastSentT = Double.NEGATIVE_INFINITY

    // Plus grand temps accepté (queue du tampon, dernier émis, battement) : garde de monotonie.
    private var maxT = Double.NEGATIVE_INFINITY
    private var lastRealT = 0.0
    private var started = false

    private val ages = FloatArray(AGE_WINDOW)
    private val agesSorted = FloatArray(AGE_WINDOW)
    private var ageCount = 0
    private var agePos = 0
    private var newRealSinceDrain = false

    private val intervals = FloatArray(WINDOW)
    private val sorted = FloatArray(WINDOW)
    private var intervalCount = 0
    private var intervalPos = 0

    /** Nombre d'échantillons réels en attente (tampon + débordement). */
    val pendingCount: Int get() = size + spill.count

    // Compteurs de diagnostic (variante « mesure ») : remis à zéro par [begin].
    var diagPushed = 0
    var diagRejected = 0
    var diagReal = 0
    var diagSynth = 0
    var diagHold = 0

    /** Date du dernier échantillon émis vers le moteur. */
    val lastSentMs: Double get() = lastSentT

    /** Retard `d` courant, en ms. */
    val delayMs: Double
        get() {
            if (ageCount >= MIN_AGES) {
                for (i in 0 until ageCount) agesSorted[i] = ages[i]
                for (i in 1 until ageCount) {
                    val v = agesSorted[i]
                    var j = i - 1
                    while (j >= 0 && agesSorted[j] > v) {
                        agesSorted[j + 1] = agesSorted[j]
                        j--
                    }
                    agesSorted[j + 1] = v
                }
                // Rang le plus proche du 90e centile : ceil(0,9 n) - 1.
                val p90 = agesSorted[(9 * ageCount + 9) / 10 - 1].toDouble()
                return (p90 + AGE_MARGIN_MS).coerceIn(MIN_DELAY_MS, MAX_DELAY_MS)
            }
            if (intervalCount < MIN_INTERVALS) return DEFAULT_DELAY_MS
            for (i in 0 until intervalCount) sorted[i] = intervals[i]
            for (i in 1 until intervalCount) {
                val v = sorted[i]
                var j = i - 1
                while (j >= 0 && sorted[j] > v) {
                    sorted[j + 1] = sorted[j]
                    j--
                }
                sorted[j + 1] = v
            }
            val median = sorted[intervalCount / 2].toDouble()
            return (DELAY_FACTOR * median).coerceIn(MIN_DELAY_MS, MAX_DELAY_MS)
        }

    /** Début de trait : le premier échantillon est envoyé tout de suite par l'appelant, ici il sert de point de départ. */
    fun begin(
        sx: Float,
        sy: Float,
        tMs: Double,
        pressure: Float,
        touchMajor: Float,
        tilt: Float,
        orientation: Float,
    ) {
        head = 0
        size = 0
        spill.clear()
        intervalCount = 0
        intervalPos = 0
        ageCount = 0
        agePos = 0
        newRealSinceDrain = false
        diagPushed = 0
        diagRejected = 0
        diagReal = 0
        diagSynth = 0
        diagHold = 0
        prev[0] = sx
        prev[1] = sy
        prev[2] = pressure
        prev[3] = touchMajor
        prev[4] = tilt
        prev[5] = orientation
        prevT = tMs
        lastSentT = tMs
        maxT = tMs
        lastRealT = tMs
        started = true
    }

    /** Oublie tout (annulation du trait, fin du trait après [flush]). */
    fun reset() {
        head = 0
        size = 0
        spill.clear()
        intervalCount = 0
        intervalPos = 0
        ageCount = 0
        agePos = 0
        newRealSinceDrain = false
        lastSentT = Double.NEGATIVE_INFINITY
        maxT = Double.NEGATIVE_INFINITY
        started = false
    }

    /** Met en tampon les échantillons réels de [src] (dans l'ordre). Sans [begin] préalable, ne fait rien. */
    fun push(src: RawSampleBuffer) {
        if (!started) return
        for (i in 0 until src.count) {
            val b = i * STRIDE
            pushOne(
                src.floats[b], src.floats[b + 1], src.timestamps[i],
                src.floats[b + 2], src.floats[b + 3], src.floats[b + 4], src.floats[b + 5],
            )
        }
    }

    fun pushOne(
        sx: Float,
        sy: Float,
        tMs: Double,
        pressure: Float,
        touchMajor: Float,
        tilt: Float,
        orientation: Float,
    ) {
        if (!started) return
        if (!(tMs > maxT)) {
            diagRejected++
            return
        }
        diagPushed++
        val interval = tMs - lastRealT
        if (interval > 0.0) {
            intervals[intervalPos] = interval.toFloat()
            intervalPos = (intervalPos + 1) % WINDOW
            if (intervalCount < WINDOW) intervalCount++
        }
        lastRealT = tMs
        maxT = tMs
        newRealSinceDrain = true
        if (size == capacity) {
            // Débordement : le plus ancien part avec le prochain lot, sans interpolation.
            val b = head * STRIDE
            spill.add(
                floats[b], floats[b + 1], times[head],
                floats[b + 2], floats[b + 3], floats[b + 4], floats[b + 5],
            )
            head = (head + 1) % capacity
            size--
        }
        val slot = (head + size) % capacity
        val b = slot * STRIDE
        floats[b] = sx
        floats[b + 1] = sy
        floats[b + 2] = pressure
        floats[b + 3] = touchMajor
        floats[b + 4] = tilt
        floats[b + 5] = orientation
        times[slot] = tMs
        size++
    }

    /**
     * Ajoute à [out] les échantillons à envoyer au moteur pour l'image de date [frameMs] (même horloge que les
     * échantillons) : réels de temps <= `frameMs - d`, puis un synthétique à `frameMs - d` s'il tombe strictement
     * entre le dernier émis et le premier échantillon restant.
     */
    fun drain(frameMs: Double, out: RawSampleBuffer) {
        if (!started) return
        if (newRealSinceDrain) {
            ages[agePos] = (frameMs - lastRealT).toFloat()
            agePos = (agePos + 1) % AGE_WINDOW
            if (ageCount < AGE_WINDOW) ageCount++
            newRealSinceDrain = false
        }
        val tAff = frameMs - delayMs
        emitSpill(out)
        while (size > 0 && times[head] <= tAff) {
            emitFrom(floats, head * STRIDE, times[head], out)
            head = (head + 1) % capacity
            size--
        }
        if (size > 0 && tAff > lastSentT && tAff > prevT) {
            val b = head * STRIDE
            val nextT = times[head]
            val u = ((tAff - prevT) / (nextT - prevT)).toFloat()
            out.add(
                lerp(prev[0], floats[b], u),
                lerp(prev[1], floats[b + 1], u),
                tAff,
                lerpSentinel(prev[2], floats[b + 2], u),
                lerpSentinel(prev[3], floats[b + 3], u),
                lerp(prev[4], floats[b + 4], u),
                lerp(prev[5], floats[b + 5], u),
            )
            // prev reste le voisin réel de gauche : l'image suivante interpole sur le même segment.
            lastSentT = tAff
            diagSynth++
        }
    }

    /** Vide tout le tampon dans l'ordre, sans échantillon synthétique (lever du doigt, commande à ordonner). */
    fun flush(out: RawSampleBuffer) {
        if (!started) return
        emitSpill(out)
        while (size > 0) {
            emitFrom(floats, head * STRIDE, times[head], out)
            head = (head + 1) % capacity
            size--
        }
    }

    /**
     * Battement (doigt immobile) : si le tampon est vide et qu'aucun échantillon n'a été émis depuis
     * [HOLD_MIN_GAP_MS], ajoute à [out] une copie du dernier point émis à `frameMs - d`. Renvoie true si ajouté.
     * Le temps reste strictement croissant et ne dépasse pas `frameMs - d` : un doigt qui repart n'est pas rattrapé
     * par un temps déjà consommé.
     */
    fun holdSample(frameMs: Double, out: RawSampleBuffer): Boolean {
        if (!started || size > 0 || spill.count > 0) return false
        val tickT = frameMs - delayMs
        if (tickT - lastSentT < HOLD_MIN_GAP_MS) return false
        out.add(prev[0], prev[1], tickT, prev[2], prev[3], prev[4], prev[5])
        diagHold++
        prevT = tickT
        lastSentT = tickT
        if (tickT > maxT) maxT = tickT
        return true
    }

    private fun emitSpill(out: RawSampleBuffer) {
        for (i in 0 until spill.count) {
            emitFrom(spill.floats, i * STRIDE, spill.timestamps[i], out)
        }
        spill.clear()
    }

    /** Émet un échantillon réel (ignoré s'il n'est pas strictement postérieur au dernier émis) et en fait le voisin de gauche. */
    private fun emitFrom(src: FloatArray, b: Int, t: Double, out: RawSampleBuffer) {
        if (t <= lastSentT) return
        diagReal++
        out.add(src[b], src[b + 1], t, src[b + 2], src[b + 3], src[b + 4], src[b + 5])
        for (k in 0 until STRIDE) prev[k] = src[b + k]
        prevT = t
        lastSentT = t
    }

    private fun lerp(a: Float, b: Float, u: Float): Float = a + (b - a) * u

    /** Pression / touchMajor : -1 = absent (doigt sans capteur) ; on ne mélange pas une valeur et l'absence. */
    private fun lerpSentinel(a: Float, b: Float, u: Float): Float =
        if (a < 0f || b < 0f) (if (u < 0.5f) a else b) else lerp(a, b, u)

    companion object {
        const val DEFAULT_CAPACITY = 256
        const val DEFAULT_DELAY_MS = 10.0
        const val MIN_DELAY_MS = 6.0
        const val MAX_DELAY_MS = 30.0
        const val DELAY_FACTOR = 1.25
        const val MIN_INTERVALS = 3
        const val HOLD_MIN_GAP_MS = 12.0
        const val MIN_AGES = 5
        const val AGE_MARGIN_MS = 1.0
        private const val AGE_WINDOW = 30
        private const val WINDOW = 15
        private const val STRIDE = EsquisseConstants.SAMPLE_FLOAT_STRIDE
    }
}
