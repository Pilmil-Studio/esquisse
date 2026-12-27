package fr.pilmil.esquisse.reference

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.BitmapRegionDecoder
import android.graphics.Rect
import android.net.Uri
import java.io.File

/**
 * Fichier de l'image de référence d'un feuillet. L'image choisie est copiée dans le dossier du feuillet (pas de
 * permission persistante à garder), recompressée en JPEG si elle dépasse [MAX_SIDE] px de côté. En mémoire, elle
 * n'a jamais plus de [MAX_SIDE] px de côté (environ 16 Mo au pire). Appels hors du thread UI.
 */
object ReferenceImageStore {
    const val MAX_SIDE = 2048
    private const val JPEG_QUALITY = 90

    fun file(feuilletDir: File): File = File(feuilletDir, ReferenceState.FILE_NAME)

    fun exists(feuilletDir: File): Boolean = file(feuilletDir).isFile

    /** Copie l'image de [uri] dans le feuillet. Renvoie (largeur, hauteur) de l'image gardée, ou null si illisible. */
    fun import(context: Context, uri: Uri, feuilletDir: File): Pair<Int, Int>? = runCatching {
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        context.contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, bounds) }
        if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return null
        val opts = BitmapFactory.Options().apply {
            inSampleSize = ReferenceGeometry.sampleSizeFor(bounds.outWidth, bounds.outHeight, MAX_SIDE)
            inPreferredConfig = Bitmap.Config.ARGB_8888
        }
        val decoded = context.contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, opts) }
            ?: return null
        // inSampleSize ne divise que par des puissances de 2 : on finit à MAX_SIDE exactement si besoin.
        val bmp = fitToMaxSide(decoded)
        try {
            val target = file(feuilletDir)
            val tmp = File(feuilletDir, ReferenceState.FILE_NAME + ".tmp")
            tmp.outputStream().use { out -> bmp.compress(Bitmap.CompressFormat.JPEG, JPEG_QUALITY, out) }
            if (!tmp.renameTo(target)) {
                tmp.delete()
                return null
            }
            bmp.width to bmp.height
        } finally {
            bmp.recycle()
        }
    }.getOrNull()

    /** Image du feuillet, prête à afficher, ou null. */
    fun load(feuilletDir: File, previewSide: Int): Bitmap? = runCatching {
        val f = file(feuilletDir)
        if (!f.isFile) return null
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeFile(f.absolutePath, bounds)
        val opts = BitmapFactory.Options().apply {
            inSampleSize = ReferenceGeometry.sampleSizeFor(bounds.outWidth, bounds.outHeight, previewSide.coerceIn(1, MAX_SIDE))
            inPreferredConfig = Bitmap.Config.ARGB_8888
        }
        BitmapFactory.decodeFile(f.absolutePath, opts)
    }.getOrNull()

    /** Prélève un pixel dans la référence locale à sa résolution conservée. */
    @Suppress("DEPRECATION")
    fun sampleColor(feuilletDir: File, fractionX: Float, fractionY: Float): Int? = runCatching {
        val decoder = BitmapRegionDecoder.newInstance(file(feuilletDir).absolutePath, false) ?: return null
        try {
            val x = (fractionX * decoder.width).toInt().coerceIn(0, decoder.width - 1)
            val y = (fractionY * decoder.height).toInt().coerceIn(0, decoder.height - 1)
            val pixel = decoder.decodeRegion(Rect(x, y, x + 1, y + 1), BitmapFactory.Options()) ?: return null
            try {
                pixel.getPixel(0, 0) or 0xFF000000.toInt()
            } finally {
                pixel.recycle()
            }
        } finally {
            decoder.recycle()
        }
    }.getOrNull()

    fun delete(feuilletDir: File) {
        runCatching { file(feuilletDir).delete() }
    }

    private fun fitToMaxSide(bmp: Bitmap): Bitmap {
        val side = maxOf(bmp.width, bmp.height)
        if (side <= MAX_SIDE) return bmp
        val scale = MAX_SIDE.toFloat() / side
        val scaled = Bitmap.createScaledBitmap(
            bmp,
            (bmp.width * scale).toInt().coerceAtLeast(1),
            (bmp.height * scale).toInt().coerceAtLeast(1),
            true,
        )
        if (scaled !== bmp) bmp.recycle()
        return scaled
    }
}
