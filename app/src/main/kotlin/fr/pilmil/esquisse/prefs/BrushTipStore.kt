package fr.pilmil.esquisse.prefs

import fr.pilmil.esquisse.engine.BrushTipBitmap
import java.io.File
import java.nio.ByteBuffer
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import kotlin.math.max
import kotlin.math.roundToInt

/**
 * Pointes bitmap des brosses personnelles : un fichier `<id>.tip` par pointe (alpha 8 bits, réduit à
 * [MAX_SIDE] px au plus pour tenir dans la mémoire d'une tablette modeste). L'identifiant est celui que le moteur
 * reçoit dans `es_brush_tip_register`.
 */
class BrushTipStore(private val dir: File) {

    /** Enregistre la pointe et renvoie son identifiant ; `null` si la limite est atteinte ou l'écriture échoue. */
    fun save(width: Int, height: Int, alpha: ByteArray): Int? {
        val ids = ids()
        if (ids.size >= MAX_TIPS || width <= 0 || height <= 0 || alpha.size < width * height) return null
        val id = (ids.maxOrNull() ?: -1) + 1
        val tip = fit(id, width, height, alpha, MAX_SIDE)
        return runCatching {
            dir.mkdirs()
            val tmp = File(dir, "$id.tmp")
            tmp.writeBytes(encode(tip))
            Files.move(tmp.toPath(), fileOf(id).toPath(), StandardCopyOption.REPLACE_EXISTING)
            id
        }.getOrNull()
    }

    fun load(id: Int): BrushTipBitmap? {
        val f = fileOf(id)
        if (id < 0 || !f.isFile || f.length() > MAX_FILE_BYTES) return null
        return runCatching { decode(id, f.readBytes()) }.getOrNull()
    }

    fun delete(id: Int) {
        fileOf(id).delete()
    }

    private fun fileOf(id: Int) = File(dir, "$id.tip")

    private fun ids(): List<Int> =
        dir.listFiles { f -> f.extension == "tip" }.orEmpty().mapNotNull { it.nameWithoutExtension.toIntOrNull() }

    companion object {
        const val MAX_SIDE = 256
        const val MAX_TIPS = 48
        private const val MAX_FILE_BYTES = 12L + MAX_SIDE * MAX_SIDE
        private const val MAGIC = 0x45544950 // "ETIP"

        fun encode(tip: BrushTipBitmap): ByteArray =
            ByteBuffer.allocate(12 + tip.alpha.size).putInt(MAGIC).putInt(tip.width).putInt(tip.height).put(tip.alpha).array()

        fun decode(id: Int, bytes: ByteArray): BrushTipBitmap? {
            if (bytes.size < 12) return null
            val buf = ByteBuffer.wrap(bytes)
            if (buf.int != MAGIC) return null
            val w = buf.int
            val h = buf.int
            if (w !in 1..MAX_SIDE || h !in 1..MAX_SIDE || bytes.size != 12 + w * h) return null
            return BrushTipBitmap(id, w, h, bytes.copyOfRange(12, bytes.size))
        }

        /** Réduit par moyenne de blocs pour que le grand côté ne dépasse pas [maxSide]. */
        fun fit(id: Int, width: Int, height: Int, alpha: ByteArray, maxSide: Int): BrushTipBitmap {
            val longSide = max(width, height)
            if (longSide <= maxSide) return BrushTipBitmap(id, width, height, alpha.copyOf(width * height))
            val scale = maxSide.toFloat() / longSide
            val nw = max(1, (width * scale).roundToInt())
            val nh = max(1, (height * scale).roundToInt())
            val out = ByteArray(nw * nh)
            for (y in 0 until nh) {
                val y0 = y * height / nh
                val y1 = max(y0 + 1, (y + 1) * height / nh)
                for (x in 0 until nw) {
                    val x0 = x * width / nw
                    val x1 = max(x0 + 1, (x + 1) * width / nw)
                    var sum = 0
                    for (sy in y0 until y1) {
                        for (sx in x0 until x1) sum += alpha[sy * width + sx].toInt() and 0xFF
                    }
                    out[y * nw + x] = (sum / ((y1 - y0) * (x1 - x0))).toByte()
                }
            }
            return BrushTipBitmap(id, nw, nh, out)
        }
    }
}
