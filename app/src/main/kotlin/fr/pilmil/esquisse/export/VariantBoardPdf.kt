package fr.pilmil.esquisse.export

import android.graphics.BitmapFactory
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.pdf.PdfDocument
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.VariantBoardItem
import java.io.File
import kotlin.math.min

internal object VariantBoardPdf {
    fun write(file: File, rows: List<Pair<FeuilletEntry, VariantBoardItem>>) {
        val pdf = PdfDocument()
        val imagePaint = Paint(Paint.FILTER_BITMAP_FLAG)
        val textPaint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply { textSize = 12f }
        try {
            rows.chunked(6).forEachIndexed { index, entries ->
                val page = pdf.startPage(PdfDocument.PageInfo.Builder(595, 842, index + 1).create())
                try {
                    entries.forEachIndexed { cell, (sheet, item) ->
                        val left = 24f + (cell % 2) * 274f
                        val top = 24f + (cell / 2) * 264f
                        requireNotNull(BitmapFactory.decodeFile(sheet.thumbFile.path)).let { bitmap ->
                            try {
                                val scale = min(250f / bitmap.width, 166f / bitmap.height)
                                page.canvas.drawBitmap(
                                    bitmap, null,
                                    RectF(left, top, left + scale * bitmap.width, top + scale * bitmap.height),
                                    imagePaint,
                                )
                            } finally {
                                bitmap.recycle()
                            }
                        }
                        val caption = "${sheet.meta.branchName ?: sheet.meta.title}\n${item.note}"
                        val layout = StaticLayout.Builder.obtain(caption, 0, caption.length, textPaint, 250)
                            .setAlignment(Layout.Alignment.ALIGN_NORMAL)
                            .setMaxLines(6)
                            .setEllipsize(android.text.TextUtils.TruncateAt.END)
                            .build()
                        page.canvas.save()
                        page.canvas.translate(left, top + 174f)
                        layout.draw(page.canvas)
                        page.canvas.restore()
                    }
                } finally {
                    pdf.finishPage(page)
                }
            }
            file.outputStream().use(pdf::writeTo)
        } finally {
            pdf.close()
        }
    }
}
