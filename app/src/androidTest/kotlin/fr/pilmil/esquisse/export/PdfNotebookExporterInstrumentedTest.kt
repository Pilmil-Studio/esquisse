package fr.pilmil.esquisse.export

import android.graphics.Bitmap
import android.graphics.pdf.PdfRenderer
import android.os.ParcelFileDescriptor
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File
import java.io.FileOutputStream
import kotlin.math.roundToInt

@RunWith(AndroidJUnit4::class)
class PdfNotebookExporterInstrumentedTest {

    @Test
    fun exportsThreeSyntheticSheetsByBandsAndVerifiesWithPdfRenderer() {
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        val maxBandRequested = intArrayOf(0)

        fun syntheticSheet(title: String, w: Int, h: Int, red: Int, green: Int, blue: Int): PdfSheetInput {
            val source = object : BandSource {
                override val width: Int = w
                override val height: Int = h
                override fun readBand(scale: Float, y0: Int, h: Int, out: ByteArray) {
                    if (h > maxBandRequested[0]) {
                        maxBandRequested[0] = h
                    }
                    assertTrue("Hauteur de bande > 256 : $h", h in 1..256)
                    val scaledW = (width * scale).roundToInt().coerceAtLeast(1)
                    var idx = 0
                    for (row in 0 until h) {
                        val globalY = y0 + row
                        val stripe = ((globalY / 32) % 2 == 0)
                        for (x in 0 until scaledW) {
                            out[idx++] = (if (stripe) red else 240).toByte()
                            out[idx++] = (if (stripe) green else 235).toByte()
                            out[idx++] = (if (stripe) blue else 225).toByte()
                            out[idx++] = 255.toByte()
                        }
                    }
                }
            }
            return PdfSheetInput(title = title, source = source)
        }

        val sheets = listOf(
            syntheticSheet("Portrait 1", w = 700, h = 1000, red = 45, green = 90, blue = 160)
                .copy(physicalPaper = fr.pilmil.esquisse.engine.PaperFormat(88.9, 127.0, 200)),
            syntheticSheet("Paysage 2", w = 1000, h = 700, red = 180, green = 80, blue = 50)
                .copy(physicalPaper = fr.pilmil.esquisse.engine.PaperFormat(127.0, 88.9, 200)),
            syntheticSheet("Portrait 3", w = 400, h = 600, red = 60, green = 130, blue = 80),
        )

        val pdfFile = File.createTempFile("carnet_test_", ".pdf", context.cacheDir)
        val progressPages = ArrayList<Int>()
        try {
            FileOutputStream(pdfFile).use { fos ->
                PdfNotebookExporter().exportToStream(
                    outputStream = fos,
                    carnetTitle = "Carnet d’essai",
                    sheets = sheets,
                    onProgress = { progressPages.add(it.currentPage) },
                )
            }

            assertTrue(pdfFile.isFile && pdfFile.length() > 0L)
            assertTrue(maxBandRequested[0] in 1..256)
            assertEquals(listOf(1, 2, 3), progressPages)

            ParcelFileDescriptor.open(pdfFile, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                PdfRenderer(pfd).use { renderer ->
                    assertEquals(3, renderer.pageCount)

                    // Page 0 : portrait
                    renderer.openPage(0).use { page0 ->
                        assertEquals(252, page0.width)
                        assertEquals(360, page0.height)
                        val bmp = Bitmap.createBitmap(page0.width, page0.height, Bitmap.Config.ARGB_8888)
                        try {
                            bmp.eraseColor(android.graphics.Color.WHITE)
                            page0.render(bmp, null, null, PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY)
                            val centerPixel = bmp.getPixel(page0.width / 2, page0.height / 2)
                            assertTrue(centerPixel != android.graphics.Color.WHITE)
                        } finally {
                            bmp.recycle()
                        }
                    }

                    // Page 1 : paysage
                    renderer.openPage(1).use { page1 ->
                        assertEquals(360, page1.width)
                        assertEquals(252, page1.height)
                    }

                    // Page 2 : portrait
                    renderer.openPage(2).use { page2 ->
                        assertEquals(595, page2.width)
                        assertEquals(842, page2.height)
                    }
                }
            }
        } finally {
            pdfFile.delete()
        }
    }
}
