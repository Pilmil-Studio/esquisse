package fr.pilmil.esquisse.export

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.graphics.pdf.PdfDocument
import java.io.OutputStream
import kotlin.math.min

/** Process-book : étapes clés du dessin et palette, en PDF A4. */
object ProcessBook {
    private const val PAGE_W = 595
    private const val PAGE_H = 842
    private const val MARGIN = 40f
    private const val PER_PAGE = 2

    /** Jusqu'à [count] étapes régulièrement réparties, la dernière (dessin courant) comprise. */
    fun steps(total: Int, count: Int = 6): List<Int> {
        if (total <= 0 || count <= 0) return emptyList()
        val n = min(total, count)
        return (1..n).map { ((it.toLong() * total + n - 1) / n).toInt() }.distinct()
    }

    /** Vrai si chaque étape demandée a été rendue : sinon le dessin courant ou sa palette manqueraient. */
    fun isComplete(requested: List<Int>, rendered: List<Int>): Boolean = requested.isNotEmpty() && requested == rendered

    fun hex(argb: Int): String = "#%06X".format(argb and 0xFFFFFF)

    fun write(
        out: OutputStream,
        title: String,
        paletteLabel: String,
        stepLabel: (Int) -> String,
        frames: List<Pair<Int, Bitmap>>,
        palette: List<Int>,
    ) {
        val pdf = PdfDocument()
        val ink = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0xFF141413.toInt() }
        val titlePaint = Paint(ink).apply {
            textSize = 24f
            typeface = Typeface.SERIF
        }
        val mono = Paint(ink).apply {
            textSize = 10f
            typeface = Typeface.MONOSPACE
        }
        val fill = Paint()
        val image = Paint(Paint.FILTER_BITMAP_FLAG)
        try {
            var number = 1
            var page = pdf.startPage(PdfDocument.PageInfo.Builder(PAGE_W, PAGE_H, number).create())
            var canvas: Canvas = page.canvas
            canvas.drawText(title, MARGIN, MARGIN + 24f, titlePaint)
            canvas.drawText(paletteLabel.uppercase(), MARGIN, MARGIN + 60f, mono)
            val swatch = (PAGE_W - 2 * MARGIN) / 8f
            palette.take(8).forEachIndexed { i, color ->
                val x = MARGIN + i * swatch
                fill.color = color
                canvas.drawRect(x, MARGIN + 70f, x + swatch - 6f, MARGIN + 110f, fill)
                canvas.drawText(hex(color), x, MARGIN + 124f, mono)
            }
            var top = MARGIN + 150f
            var onPage = 0
            val slot = (PAGE_H - top - MARGIN) / PER_PAGE
            frames.forEach { (step, bitmap) ->
                if (onPage == PER_PAGE) {
                    pdf.finishPage(page)
                    number++
                    page = pdf.startPage(PdfDocument.PageInfo.Builder(PAGE_W, PAGE_H, number).create())
                    canvas = page.canvas
                    top = MARGIN
                    onPage = 0
                }
                val y = top + onPage * slot
                canvas.drawText(stepLabel(step).uppercase(), MARGIN, y + 10f, mono)
                val scale = min((PAGE_W - 2 * MARGIN) / bitmap.width, (slot - 30f) / bitmap.height)
                val dst = RectF(MARGIN, y + 18f, MARGIN + bitmap.width * scale, y + 18f + bitmap.height * scale)
                canvas.drawBitmap(bitmap, null, dst, image)
                onPage++
            }
            pdf.finishPage(page)
            pdf.writeTo(out)
        } finally {
            pdf.close()
        }
    }
}
