package fr.pilmil.esquisse.export

import android.graphics.Bitmap
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.library.PageDocumentWriter
import fr.pilmil.esquisse.library.PdfImportMemory
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer

/**
 * Écrit une page dans un document neuf avec un moteur sans écran : la page sur le calque du bas, un calque vide au-dessus,
 * actif à l'ouverture, pour annoter sans toucher à la page. Un seul thread de travail.
 */
class HeadlessPageWriter(
    private val engineBudgetBytes: Long = PdfImportMemory.PAGE_ENGINE_BUDGET_BYTES,
    private val layerName: String = PAGE_LAYER_NAME,
) : PageDocumentWriter<Bitmap> {
    /** Gardé d'une page à l'autre : la mémoire d'un tampon direct n'est rendue qu'au passage du ramasse-miettes. */
    private var pixels: ByteBuffer? = null

    override fun write(dir: File, image: Bitmap, plan: PdfPagePlan): List<Int> {
        val engine = EsquisseEngine(engineBudgetBytes, plan.canvasWidth, plan.canvasHeight, 1f, headless = true)
        try {
            if (!engine.isCreated) throw IOException("Moteur indisponible")
            check("ouverture", engine.docOpen(dir.absolutePath))
            val page = check("image", engine.importImage(copy(image), image.width, image.height, EsquisseConstants.IMPORT_NORMAL))
            // À l'ouverture, le moteur active le calque du haut : la page doit être dessous.
            check("ordre des calques", engine.layerMove(page, 0))
            check("nom du calque", engine.layerSetName(page, layerName))
            check("enregistrement", engine.docClose())
            return listOf(page)
        } finally {
            engine.destroy()
        }
    }

    override fun close() {
        pixels = null
    }

    private fun copy(image: Bitmap): ByteBuffer {
        val needed = image.width * image.height * 4
        val buffer = pixels?.takeIf { it.capacity() >= needed } ?: ByteBuffer.allocateDirect(needed).also { pixels = it }
        buffer.clear()
        image.copyPixelsToBuffer(buffer)
        buffer.rewind()
        return buffer
    }

    private fun check(step: String, rc: Int): Int {
        if (rc < 0) throw IOException("Page PDF, $step : code $rc")
        return rc
    }

    private companion object {
        const val PAGE_LAYER_NAME = "PDF"
    }
}
