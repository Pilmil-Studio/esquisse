package fr.pilmil.esquisse.color

import kotlin.math.cbrt
import kotlin.math.pow
import kotlin.math.sqrt

class DominantColors private constructor()

fun dominantColors(
    rgba: ByteArray,
    width: Int,
    height: Int,
    max: Int = 12,
    seed: Long = 1L,
): List<Int> {
    if (width <= 0 || height <= 0 || max <= 0) return emptyList()
    val totalPixels = width.toLong() * height.toLong()
    if (rgba.size < totalPixels * 4L) return emptyList()

    // 1. Collect non-transparent pixels, with sampling limit ~10,000 pixels
    val targetSamples = 10_000
    val step = if (totalPixels > targetSamples) {
        (totalPixels / targetSamples).toInt().coerceAtLeast(1)
    } else {
        1
    }

    val oklabPoints = mutableListOf<FloatArray>() // [L, a, b]
    var idx = 0L
    var y = 0
    while (y < height) {
        var x = 0
        while (x < width) {
            val pixelIdx = (y.toLong() * width.toLong() + x.toLong()) * 4L
            val a = rgba[(pixelIdx + 3).toInt()].toInt() and 0xFF
            if (a > 0) {
                if (idx % step == 0L) {
                    val r8 = rgba[pixelIdx.toInt()].toInt() and 0xFF
                    val g8 = rgba[(pixelIdx + 1).toInt()].toInt() and 0xFF
                    val b8 = rgba[(pixelIdx + 2).toInt()].toInt() and 0xFF
                    oklabPoints.add(srgbToOklab(r8, g8, b8))
                }
                idx++
            }
            x++
        }
        y++
    }

    if (oklabPoints.isEmpty()) return emptyList()

    val k = max.coerceAtMost(oklabPoints.size)
    if (k == 0) return emptyList()

    // 2. K-means initialization with deterministic pseudorandom generator based on seed
    val centroids = mutableListOf<FloatArray>()
    val rng = SimpleRng(seed)
    
    // Pick first centroid randomly
    val firstIdx = rng.nextInt(oklabPoints.size)
    centroids.add(oklabPoints[firstIdx].copyOf())

    // Pick remaining centroids using K-means++ or simple random without replacement
    while (centroids.size < k) {
        val nextIdx = rng.nextInt(oklabPoints.size)
        val candidate = oklabPoints[nextIdx]
        // ensure distinct or just add
        if (!centroids.any { it[0] == candidate[0] && it[1] == candidate[1] && it[2] == candidate[2] }) {
            centroids.add(candidate.copyOf())
        } else {
            // fallback random
            centroids.add(oklabPoints[rng.nextInt(oklabPoints.size)].copyOf())
        }
    }

    val assignments = IntArray(oklabPoints.size)
    val maxIterations = 20
    var iteration = 0

    while (iteration < maxIterations) {
        var changed = false
        val clusterSums = Array(centroids.size) { FloatArray(3) }
        val clusterCounts = IntArray(centroids.size)

        // Assign points to nearest centroid
        for (i in oklabPoints.indices) {
            val pt = oklabPoints[i]
            var bestC = 0
            var minDist = Float.MAX_VALUE
            for (c in centroids.indices) {
                val ct = centroids[c]
                val dl = pt[0] - ct[0]
                val da = pt[1] - ct[1]
                val db = pt[2] - ct[2]
                val dist = dl * dl + da * da + db * db
                if (dist < minDist) {
                    minDist = dist
                    bestC = c
                }
            }
            if (assignments[i] != bestC) {
                assignments[i] = bestC
                changed = true
            }
            clusterSums[bestC][0] += pt[0]
            clusterSums[bestC][1] += pt[1]
            clusterSums[bestC][2] += pt[2]
            clusterCounts[bestC]++
        }

        // Update centroids
        for (c in centroids.indices) {
            if (clusterCounts[c] > 0) {
                centroids[c][0] = clusterSums[c][0] / clusterCounts[c]
                centroids[c][1] = clusterSums[c][1] / clusterCounts[c]
                centroids[c][2] = clusterSums[c][2] / clusterCounts[c]
            }
        }

        if (!changed) break
        iteration++
    }

    // Convert centroids back to ARGB and sort by cluster size descending
    val clusterSizes = IntArray(centroids.size)
    for (a in assignments) {
        clusterSizes[a]++
    }

    val indexedCentroids = centroids.indices.map { i ->
        Triple(i, clusterSizes[i], centroids[i])
    }.sortedByDescending { it.second }

    val resultColors = mutableListOf<Int>()
    for ((_, size, lab) in indexedCentroids) {
        if (size > 0) {
            resultColors.add(oklabToArgb(lab[0], lab[1], lab[2]))
        }
    }

    return resultColors
}

private fun srgbToLinear(c8: Int): Float {
    val c = c8 / 255f
    return if (c <= 0.04045f) {
        c / 12.92f
    } else {
        ((c + 0.055f) / 1.055f).pow(2.4f)
    }
}

private fun linearToSrgb(l: Float): Int {
    val c = if (l <= 0.0031308f) {
        l * 12.92f
    } else {
        1.055f * l.pow(1f / 2.4f) - 0.055f
    }
    return (c.coerceIn(0f, 1f) * 255f).toInt()
}

private fun srgbToOklab(r8: Int, g8: Int, b8: Int): FloatArray {
    val r = srgbToLinear(r8)
    val g = srgbToLinear(g8)
    val b = srgbToLinear(b8)

    val lCbrt = cbrt(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b)
    val mCbrt = cbrt(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b)
    val sCbrt = cbrt(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b)

    val l = 0.2104542553f * lCbrt + 0.7936177850f * mCbrt - 0.0040720468f * sCbrt
    val a = 1.9779984951f * lCbrt - 2.4285922050f * mCbrt + 0.4505937099f * sCbrt
    val bVal = 0.0259040371f * lCbrt + 0.7827717662f * mCbrt - 0.8086757660f * sCbrt

    return floatArrayOf(l, a, bVal)
}

private fun oklabToArgb(l: Float, a: Float, b: Float): Int {
    val lPrime = l + 0.3963377774f * a + 0.2158037573f * b
    val mPrime = l - 0.1055613458f * a - 0.0638541728f * b
    val sPrime = l - 0.0894841775f * a - 1.2914855480f * b

    val l3 = lPrime.pow(3f)
    val m3 = mPrime.pow(3f)
    val s3 = sPrime.pow(3f)

    val rLin = +4.0767416621f * l3 - 3.3077115913f * m3 + 0.2309699292f * s3
    val gLin = -1.2684380046f * l3 + 2.6097574011f * m3 - 0.3413193965f * s3
    val bLin = -0.0041960863f * l3 - 0.7034186147f * m3 + 1.7076147010f * s3

    val r8 = linearToSrgb(rLin)
    val g8 = linearToSrgb(gLin)
    val b8 = linearToSrgb(bLin)

    return (0xFF shl 24) or (r8 shl 16) or (g8 shl 8) or b8
}

private class SimpleRng(seed: Long) {
    private var state: Long = seed xor 0x5DEECE66DL

    fun nextInt(bound: Int): Int {
        state = (state * 0x5DEECE66DL + 0xBL) and ((1L shl 48) - 1L)
        val val32 = (state ushr 17).toInt()
        return kotlin.math.abs(val32) % bound
    }
}
