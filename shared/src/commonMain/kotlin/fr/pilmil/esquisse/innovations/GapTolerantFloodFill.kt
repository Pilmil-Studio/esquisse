package fr.pilmil.esquisse.innovations

import kotlin.math.abs

/** Piste 9 : Remplissage « sous le trait » tolérant les brèches avec débordement sous-pixel. */
object GapTolerantFloodFill {

    fun fillUnderLineart(
        refArgb: IntArray,
        targetArgb: IntArray,
        width: Int,
        height: Int,
        seedX: Int,
        seedY: Int,
        fillArgb: Int,
        gapCloseRadiusPx: Int = 2,
        expandUnderLinePx: Int = 1,
    ): Int {
        if (width <= 0 || height <= 0) return 0
        if (refArgb.size < width * height || targetArgb.size < width * height) return 0
        if (seedX !in 0 until width || seedY !in 0 until height) return 0

        val n = width * height
        val rawBarrier = BooleanArray(n) { i -> ((refArgb[i] ushr 24) and 0xFF) >= 96 }
        if (rawBarrier[seedY * width + seedX]) return 0

        // Fermeture morphologique légère (dilatation puis érosion) pour ponter les micro-brèches.
        val barrier = if (gapCloseRadiusPx > 0) {
            val dilated = dilate(rawBarrier, width, height, gapCloseRadiusPx)
            erode(dilated, width, height, gapCloseRadiusPx)
        } else {
            rawBarrier
        }

        val effectiveBarrier = BooleanArray(n) { i -> rawBarrier[i] || barrier[i] }
        if (effectiveBarrier[seedY * width + seedX]) return 0

        val visited = BooleanArray(n)
        val queue = IntArray(n)
        var head = 0
        var tail = 0
        val start = seedY * width + seedX
        visited[start] = true
        queue[tail++] = start

        var filled = 0
        while (head < tail) {
            val idx = queue[head++]
            targetArgb[idx] = fillArgb
            filled++
            val x = idx % width
            val y = idx / width
            if (x > 0 && !visited[idx - 1] && !effectiveBarrier[idx - 1]) {
                visited[idx - 1] = true
                queue[tail++] = idx - 1
            }
            if (x + 1 < width && !visited[idx + 1] && !effectiveBarrier[idx + 1]) {
                visited[idx + 1] = true
                queue[tail++] = idx + 1
            }
            if (y > 0 && !visited[idx - width] && !effectiveBarrier[idx - width]) {
                visited[idx - width] = true
                queue[tail++] = idx - width
            }
            if (y + 1 < height && !visited[idx + width] && !effectiveBarrier[idx + width]) {
                visited[idx + width] = true
                queue[tail++] = idx + width
            }
        }

        // Débordement sous le trait pour éviter tout liseré blanc.
        if (expandUnderLinePx > 0 && filled > 0) {
            val extra = BooleanArray(n)
            for (y in 0 until height) {
                for (x in 0 until width) {
                    val idx = y * width + x
                    if (!visited[idx]) continue
                    for (dy in -expandUnderLinePx..expandUnderLinePx) {
                        for (dx in -expandUnderLinePx..expandUnderLinePx) {
                            if (abs(dx) + abs(dy) > expandUnderLinePx) continue
                            val nx = x + dx
                            val ny = y + dy
                            if (nx in 0 until width && ny in 0 until height) {
                                val nIdx = ny * width + nx
                                if (!visited[nIdx] && rawBarrier[nIdx]) extra[nIdx] = true
                            }
                        }
                    }
                }
            }
            for (i in 0 until n) {
                if (extra[i]) {
                    targetArgb[i] = fillArgb
                    filled++
                }
            }
        }
        return filled
    }

    private fun dilate(src: BooleanArray, w: Int, h: Int, r: Int): BooleanArray {
        val out = BooleanArray(src.size)
        for (y in 0 until h) {
            for (x in 0 until w) {
                if (!src[y * w + x]) continue
                for (dy in -r..r) {
                    for (dx in -r..r) {
                        val nx = x + dx
                        val ny = y + dy
                        if (nx in 0 until w && ny in 0 until h) out[ny * w + nx] = true
                    }
                }
            }
        }
        return out
    }

    private fun erode(src: BooleanArray, w: Int, h: Int, r: Int): BooleanArray {
        val out = BooleanArray(src.size)
        for (y in 0 until h) {
            for (x in 0 until w) {
                var all = true
                loop@ for (dy in -r..r) {
                    for (dx in -r..r) {
                        val nx = x + dx
                        val ny = y + dy
                        if (nx !in 0 until w || ny !in 0 until h || !src[ny * w + nx]) {
                            all = false
                            break@loop
                        }
                    }
                }
                out[y * w + x] = all
            }
        }
        return out
    }
}
