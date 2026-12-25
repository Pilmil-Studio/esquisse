package fr.pilmil.esquisse.provenance

/**
 * Matrice QR Code (ISO/IEC 18004) produite hors ligne.
 * L'appelant doit ajouter une zone calme (bordure claire) de 4 modules autour de la matrice.
 */
class QrMatrix(
    val version: Int,
    val size: Int,
    val modules: BooleanArray,
) {
    fun isDark(x: Int, y: Int): Boolean = modules[y * size + x]
}

/**
 * Générateur QR Code en Kotlin pur, mode octet UTF-8, correction d'erreur niveau M, versions 1 à 10.
 * Aucune dépendance Android ni tierce : utilisable pour afficher hors ligne une fiche de clé publique.
 */
object OfflineQrCode {

    const val QUIET_ZONE_MODULES = 4
    private const val MIN_VERSION = 1
    private const val MAX_VERSION = 10

    // (ecCodewordsPerBlock, g1Blocks, g1DataCodewords, g2Blocks, g2DataCodewords) pour niveau M (Table 9 ISO 18004)
    private val ECC_M_BLOCKS = arrayOf(
        intArrayOf(0, 0, 0, 0, 0),
        intArrayOf(10, 1, 16, 0, 0),
        intArrayOf(16, 1, 28, 0, 0),
        intArrayOf(26, 1, 44, 0, 0),
        intArrayOf(18, 2, 32, 0, 0),
        intArrayOf(24, 2, 43, 0, 0),
        intArrayOf(16, 4, 27, 0, 0),
        intArrayOf(18, 4, 31, 0, 0),
        intArrayOf(22, 2, 38, 2, 39),
        intArrayOf(22, 3, 36, 2, 37),
        intArrayOf(26, 4, 43, 1, 44),
    )

    private val ALIGN_CENTERS = arrayOf(
        intArrayOf(),
        intArrayOf(),
        intArrayOf(6, 18),
        intArrayOf(6, 22),
        intArrayOf(6, 26),
        intArrayOf(6, 30),
        intArrayOf(6, 34),
        intArrayOf(6, 22, 38),
        intArrayOf(6, 24, 42),
        intArrayOf(6, 26, 46),
        intArrayOf(6, 28, 50),
    )

    private val GF_EXP = IntArray(512)
    private val GF_LOG = IntArray(256)

    init {
        var x = 1
        for (i in 0 until 255) {
            GF_EXP[i] = x
            GF_LOG[x] = i
            x = x shl 1
            if ((x and 0x100) != 0) {
                x = x xor 0x11d
            }
        }
        for (i in 255 until 512) {
            GF_EXP[i] = GF_EXP[i - 255]
        }
    }

    fun maxByteCapacity(version: Int = MAX_VERSION): Int {
        require(version in MIN_VERSION..MAX_VERSION)
        val spec = ECC_M_BLOCKS[version]
        val totalDataCw = spec[1] * spec[2] + spec[3] * spec[4]
        val headerBits = 4 + if (version <= 9) 8 else 16
        return (totalDataCw * 8 - headerBits) / 8
    }

    fun encodeOrNull(text: String): QrMatrix? = encodeBytesOrNull(text.encodeToByteArray())

    fun encodeBytesOrNull(payload: ByteArray): QrMatrix? {
        val version = chooseVersion(payload.size) ?: return null
        val spec = ECC_M_BLOCKS[version]
        val totalDataCw = spec[1] * spec[2] + spec[3] * spec[4]
        val dataCw = buildDataCodewords(payload, version, totalDataCw)
        val finalCw = interleaveWithEcc(dataCw, spec)

        val size = 17 + version * 4
        val base = BooleanArray(size * size)
        val isFunc = BooleanArray(size * size)

        drawFunctionPatterns(base, isFunc, size, version)
        placeDataBits(base, isFunc, size, finalCw)

        var bestMask = 0
        var bestPenalty = Int.MAX_VALUE
        var bestModules = BooleanArray(0)
        for (mask in 0..7) {
            val candidate = base.copyOf()
            applyMask(candidate, isFunc, size, mask)
            drawFormatBits(candidate, size, mask)
            val penalty = computePenalty(candidate, size)
            if (penalty < bestPenalty) {
                bestPenalty = penalty
                bestMask = mask
                bestModules = candidate
            }
        }
        if (bestModules.isEmpty()) {
            bestModules = base.copyOf()
            applyMask(bestModules, isFunc, size, bestMask)
            drawFormatBits(bestModules, size, bestMask)
        }
        return QrMatrix(version = version, size = size, modules = bestModules)
    }

    internal fun verifyBlockSyndromes(payload: ByteArray): Boolean {
        val version = chooseVersion(payload.size) ?: return false
        val spec = ECC_M_BLOCKS[version]
        val ecPerBlock = spec[0]
        val g1Blocks = spec[1]
        val g1Len = spec[2]
        val g2Blocks = spec[3]
        val g2Len = spec[4]
        val totalDataCw = g1Blocks * g1Len + g2Blocks * g2Len
        val dataCw = buildDataCodewords(payload, version, totalDataCw)
        val gen = rsGeneratorPoly(ecPerBlock)
        var offset = 0
        repeat(g1Blocks) {
            val block = dataCw.copyOfRange(offset, offset + g1Len)
            offset += g1Len
            val full = block + rsRemainder(block, gen, ecPerBlock)
            if (!checkSyndromesZero(full, ecPerBlock)) return false
        }
        repeat(g2Blocks) {
            val block = dataCw.copyOfRange(offset, offset + g2Len)
            offset += g2Len
            val full = block + rsRemainder(block, gen, ecPerBlock)
            if (!checkSyndromesZero(full, ecPerBlock)) return false
        }
        return true
    }

    private fun checkSyndromesZero(codeword: IntArray, ecCount: Int): Boolean {
        for (i in 0 until ecCount) {
            val root = GF_EXP[i]
            var acc = 0
            for (c in codeword) {
                acc = gfMul(acc, root) xor c
            }
            if (acc != 0) return false
        }
        return true
    }

    private fun chooseVersion(byteCount: Int): Int? {
        for (v in MIN_VERSION..MAX_VERSION) {
            if (byteCount <= maxByteCapacity(v)) return v
        }
        return null
    }

    private fun buildDataCodewords(payload: ByteArray, version: Int, totalDataCw: Int): IntArray {
        val totalBits = totalDataCw * 8
        val bits = IntArray(totalBits)
        var bitPos = 0

        fun appendBits(value: Int, count: Int) {
            for (i in count - 1 downTo 0) {
                if (bitPos < totalBits) {
                    bits[bitPos++] = (value ushr i) and 1
                }
            }
        }

        // Mode octet = 0100
        appendBits(0b0100, 4)
        appendBits(payload.size, if (version <= 9) 8 else 16)
        for (b in payload) {
            appendBits(b.toInt() and 0xff, 8)
        }
        // Terminateur (jusqu'à 4 zéros)
        val terminatorLen = minOf(4, totalBits - bitPos)
        repeat(terminatorLen) { bits[bitPos++] = 0 }
        // Alignement sur frontière d'octet
        while (bitPos % 8 != 0 && bitPos < totalBits) {
            bits[bitPos++] = 0
        }

        val cw = IntArray(totalDataCw)
        val writtenBytes = bitPos / 8
        for (i in 0 until writtenBytes) {
            var v = 0
            for (b in 0..7) {
                v = (v shl 1) or bits[i * 8 + b]
            }
            cw[i] = v
        }
        // Octets de bourrage alternés 0xEC, 0x11
        var padIdx = 0
        for (i in writtenBytes until totalDataCw) {
            cw[i] = if (padIdx % 2 == 0) 0xEC else 0x11
            padIdx++
        }
        return cw
    }

    private fun interleaveWithEcc(dataCw: IntArray, spec: IntArray): IntArray {
        val ecPerBlock = spec[0]
        val g1Blocks = spec[1]
        val g1Len = spec[2]
        val g2Blocks = spec[3]
        val g2Len = spec[4]
        val numBlocks = g1Blocks + g2Blocks
        val gen = rsGeneratorPoly(ecPerBlock)

        val dataBlocks = ArrayList<IntArray>(numBlocks)
        val eccBlocks = ArrayList<IntArray>(numBlocks)
        var offset = 0
        repeat(g1Blocks) {
            val block = dataCw.copyOfRange(offset, offset + g1Len)
            offset += g1Len
            dataBlocks.add(block)
            eccBlocks.add(rsRemainder(block, gen, ecPerBlock))
        }
        repeat(g2Blocks) {
            val block = dataCw.copyOfRange(offset, offset + g2Len)
            offset += g2Len
            dataBlocks.add(block)
            eccBlocks.add(rsRemainder(block, gen, ecPerBlock))
        }

        val maxDataLen = maxOf(g1Len, g2Len)
        val totalOut = dataCw.size + numBlocks * ecPerBlock
        val out = IntArray(totalOut)
        var dst = 0
        for (i in 0 until maxDataLen) {
            for (b in 0 until numBlocks) {
                if (i < dataBlocks[b].size) {
                    out[dst++] = dataBlocks[b][i]
                }
            }
        }
        for (i in 0 until ecPerBlock) {
            for (b in 0 until numBlocks) {
                out[dst++] = eccBlocks[b][i]
            }
        }
        return out
    }

    private fun gfMul(a: Int, b: Int): Int {
        if (a == 0 || b == 0) return 0
        return GF_EXP[GF_LOG[a] + GF_LOG[b]]
    }

    private fun rsGeneratorPoly(degree: Int): IntArray {
        var poly = intArrayOf(1)
        for (i in 0 until degree) {
            val next = IntArray(poly.size + 1)
            val root = GF_EXP[i]
            for (j in poly.indices) {
                next[j] = next[j] xor poly[j]
                next[j + 1] = next[j + 1] xor gfMul(poly[j], root)
            }
            poly = next
        }
        return poly
    }

    private fun rsRemainder(data: IntArray, generator: IntArray, degree: Int): IntArray {
        val rem = IntArray(degree)
        for (b in data) {
            val factor = b xor rem[0]
            for (i in 0 until degree - 1) {
                rem[i] = rem[i + 1]
            }
            rem[degree - 1] = 0
            if (factor != 0) {
                for (i in 0 until degree) {
                    rem[i] = rem[i] xor gfMul(generator[i + 1], factor)
                }
            }
        }
        return rem
    }

    private fun drawFunctionPatterns(modules: BooleanArray, isFunc: BooleanArray, size: Int, version: Int) {
        fun setFunc(x: Int, y: Int, dark: Boolean) {
            if (x in 0 until size && y in 0 until size) {
                val idx = y * size + x
                modules[idx] = dark
                isFunc[idx] = true
            }
        }

        fun drawFinder(cx: Int, cy: Int) {
            for (dy in -4..4) {
                for (dx in -4..4) {
                    val dist = maxOf(kotlin.math.abs(dx), kotlin.math.abs(dy))
                    val dark = dist != 2 && dist != 4
                    setFunc(cx + dx, cy + dy, dark)
                }
            }
        }

        fun drawAlignment(cx: Int, cy: Int) {
            for (dy in -2..2) {
                for (dx in -2..2) {
                    val dist = maxOf(kotlin.math.abs(dx), kotlin.math.abs(dy))
                    setFunc(cx + dx, cy + dy, dist != 1)
                }
            }
        }

        // Motifs de positionnement (3 coins)
        drawFinder(3, 3)
        drawFinder(size - 4, 3)
        drawFinder(3, size - 4)

        // Motifs de synchronisation
        for (i in 8 until size - 8) {
            val dark = i % 2 == 0
            setFunc(i, 6, dark)
            setFunc(6, i, dark)
        }

        // Motifs d'alignement (versions >= 2)
        val centers = ALIGN_CENTERS[version]
        for (cy in centers) {
            for (cx in centers) {
                val inTopLeft = cx <= 8 && cy <= 8
                val inTopRight = cx >= size - 9 && cy <= 8
                val inBottomLeft = cx <= 8 && cy >= size - 9
                if (!inTopLeft && !inTopRight && !inBottomLeft) {
                    drawAlignment(cx, cy)
                }
            }
        }

        // Réserve des zones de format (remplies après masquage)
        for (i in 0..8) {
            if (i != 6) {
                setFunc(8, i, false)
                setFunc(i, 8, false)
            }
        }
        for (i in 0..7) {
            setFunc(size - 1 - i, 8, false)
            setFunc(8, size - 1 - i, false)
        }
        // Module sombre obligatoire
        setFunc(8, size - 8, true)

        // Informations de version (versions >= 7, BCH(18,6) polynôme 0x1F25)
        if (version >= 7) {
            var rem = version
            repeat(12) {
                rem = (rem shl 1) xor (((rem ushr 11) and 1) * 0x1f25)
            }
            val bits = (version shl 12) or rem
            for (i in 0 until 18) {
                val dark = ((bits ushr i) and 1) != 0
                val a = size - 11 + (i % 3)
                val b = i / 3
                setFunc(a, b, dark)
                setFunc(b, a, dark)
            }
        }
    }

    private fun placeDataBits(modules: BooleanArray, isFunc: BooleanArray, size: Int, codewords: IntArray) {
        val totalBits = codewords.size * 8
        var bitIdx = 0
        var right = size - 1
        while (right >= 1) {
            if (right == 6) right = 5
            for (vert in 0 until size) {
                for (j in 0..1) {
                    val x = right - j
                    val upward = ((right + 1) and 2) == 0
                    val y = if (upward) size - 1 - vert else vert
                    val idx = y * size + x
                    if (!isFunc[idx] && bitIdx < totalBits) {
                        val cw = codewords[bitIdx ushr 3]
                        val bit = (cw ushr (7 - (bitIdx and 7))) and 1
                        modules[idx] = bit != 0
                        bitIdx++
                    }
                }
            }
            right -= 2
        }
    }

    private fun applyMask(modules: BooleanArray, isFunc: BooleanArray, size: Int, mask: Int) {
        for (y in 0 until size) {
            for (x in 0 until size) {
                val idx = y * size + x
                if (isFunc[idx]) continue
                val invert = when (mask) {
                    0 -> (x + y) % 2 == 0
                    1 -> y % 2 == 0
                    2 -> x % 3 == 0
                    3 -> (x + y) % 3 == 0
                    4 -> ((y / 2) + (x / 3)) % 2 == 0
                    5 -> ((x * y) % 2) + ((x * y) % 3) == 0
                    6 -> (((x * y) % 2) + ((x * y) % 3)) % 2 == 0
                    else -> (((x + y) % 2) + ((x * y) % 3)) % 2 == 0
                }
                if (invert) modules[idx] = !modules[idx]
            }
        }
    }

    private fun drawFormatBits(modules: BooleanArray, size: Int, mask: Int) {
        // Niveau M = 00
        val data = (0b00 shl 3) or mask
        var rem = data
        repeat(10) {
            rem = (rem shl 1) xor (((rem ushr 9) and 1) * 0x537)
        }
        val bits = ((data shl 10) or rem) xor 0x5412

        fun set(x: Int, y: Int, dark: Boolean) {
            modules[y * size + x] = dark
        }

        for (i in 0..5) set(8, i, ((bits ushr i) and 1) != 0)
        set(8, 7, ((bits ushr 6) and 1) != 0)
        set(8, 8, ((bits ushr 7) and 1) != 0)
        set(7, 8, ((bits ushr 8) and 1) != 0)
        for (i in 9..14) set(14 - i, 8, ((bits ushr i) and 1) != 0)

        for (i in 0..7) set(size - 1 - i, 8, ((bits ushr i) and 1) != 0)
        for (i in 8..14) set(8, size - 15 + i, ((bits ushr i) and 1) != 0)
        set(8, size - 8, true)
    }

    private fun computePenalty(modules: BooleanArray, size: Int): Int {
        var score = 0
        // Règle 1 : lignes et colonnes consécutives de >= 5 modules identiques
        for (y in 0 until size) {
            var runColor = modules[y * size]
            var runLen = 1
            for (x in 1 until size) {
                val c = modules[y * size + x]
                if (c == runColor) {
                    runLen++
                } else {
                    if (runLen >= 5) score += 3 + (runLen - 5)
                    runColor = c
                    runLen = 1
                }
            }
            if (runLen >= 5) score += 3 + (runLen - 5)
        }
        for (x in 0 until size) {
            var runColor = modules[x]
            var runLen = 1
            for (y in 1 until size) {
                val c = modules[y * size + x]
                if (c == runColor) {
                    runLen++
                } else {
                    if (runLen >= 5) score += 3 + (runLen - 5)
                    runColor = c
                    runLen = 1
                }
            }
            if (runLen >= 5) score += 3 + (runLen - 5)
        }
        // Règle 2 : blocs 2x2 uniformes
        for (y in 0 until size - 1) {
            for (x in 0 until size - 1) {
                val c = modules[y * size + x]
                if (c == modules[y * size + x + 1] &&
                    c == modules[(y + 1) * size + x] &&
                    c == modules[(y + 1) * size + x + 1]
                ) {
                    score += 3
                }
            }
        }
        // Règle 3 : motifs similaires au repère de positionnement (1:1:3:1:1 + 4 clairs)
        for (y in 0 until size) {
            for (x in 0..size - 11) {
                if (matchesFinderLike(modules, size, x, y, dx = 1, dy = 0)) score += 40
            }
        }
        for (x in 0 until size) {
            for (y in 0..size - 11) {
                if (matchesFinderLike(modules, size, x, y, dx = 0, dy = 1)) score += 40
            }
        }
        // Règle 4 : équilibre clair/sombre
        var darkCount = 0
        for (m in modules) {
            if (m) darkCount++
        }
        val total = size * size
        val k = kotlin.math.abs(darkCount * 20 - total * 10) / total
        score += k * 10
        return score
    }

    private fun matchesFinderLike(
        modules: BooleanArray,
        size: Int,
        x0: Int,
        y0: Int,
        dx: Int,
        dy: Int,
    ): Boolean {
        fun darkAt(step: Int): Boolean = modules[(y0 + dy * step) * size + (x0 + dx * step)]
        val patternA = !darkAt(0) && !darkAt(1) && !darkAt(2) && !darkAt(3) &&
            darkAt(4) && !darkAt(5) && darkAt(6) && darkAt(7) && darkAt(8) && !darkAt(9) && darkAt(10)
        val patternB = darkAt(0) && !darkAt(1) && darkAt(2) && darkAt(3) && darkAt(4) &&
            !darkAt(5) && darkAt(6) && !darkAt(7) && !darkAt(8) && !darkAt(9) && !darkAt(10)
        return patternA || patternB
    }
}
