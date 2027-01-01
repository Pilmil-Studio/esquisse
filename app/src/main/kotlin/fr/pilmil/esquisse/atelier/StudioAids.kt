package fr.pilmil.esquisse.atelier

import android.content.Context
import android.graphics.Bitmap
import android.net.Uri
import android.provider.DocumentsContract
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.export.ProcessBook
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.LibraryRepository
import java.nio.ByteBuffer
import java.util.concurrent.Executors
import kotlin.math.cos
import kotlin.math.sin

/** Planches de bande dessinée, aide à l'ombrage et process-book d'un feuillet. */
class StudioAids(
    private val controller: AtelierController,
    private val view: EsquisseCanvasView,
    private val context: Context,
    private val feuillet: FeuilletEntry,
) {
    private val repo by lazy { LibraryRepository(context.filesDir) }
    private val io by lazy { Executors.newSingleThreadExecutor() }
    private val meta by lazy { repo.readFeuilletMeta(feuillet.dir) }

    /** null : pas de planche sur ce feuillet. */
    var comic by mutableStateOf(meta.comicPanels)
        private set

    var exportingBook by mutableStateOf(false)
        private set

    init {
        view.onVectorEraserIncomplete = { controller.onWarning(context.getString(R.string.aids_vector_eraser_incomplete)) }
    }

    val paperDpi: Int? get() = meta.physicalPaper?.dpi

    fun setComicPanels(settings: ComicPanelSettings?) {
        val next = settings?.normalized()
        comic = next
        io.execute { runCatching { repo.saveFeuilletComicPanels(feuillet.dir, next) } }
    }

    /** Ombre portée de l'encrage du calque actif, sur un nouveau calque. [lightDeg] : 0 à droite, 90 en bas. */
    fun addShadow(lightDeg: Int, distancePx: Int, argb: Int) {
        val source = controller.activeLayerId
        val radians = Math.toRadians(lightDeg.toDouble())
        view.runOnEngine(redraw = true) { e ->
            val rc = e.shadingPass(source, cos(radians).toFloat(), sin(radians).toFloat(), distancePx, argb)
            view.post {
                if (rc > 0) {
                    controller.onSuccess(context.getString(R.string.aids_shadow_done), true)
                } else {
                    controller.reportError(if (rc == 0) EsquisseConstants.ES_ERR_STATE else rc)
                }
            }
            if (rc > 0) controller.refreshLayers()
        }
    }

    /** Rejoue les étapes clés (une par tâche moteur, l'interface reste libre) puis écrit le PDF. */
    fun exportProcessBook(uri: Uri, title: String) {
        if (exportingBook) return
        exportingBook = true
        view.runOnEngine { e ->
            val steps = ProcessBook.steps(e.historyCount())
            renderStep(uri, title, steps, 0, ArrayList())
        }
    }

    private fun renderStep(uri: Uri, title: String, steps: List<Int>, index: Int, frames: MutableList<Pair<Int, Bitmap>>) {
        view.runOnEngine { e ->
            if (index < steps.size) {
                val raw = ByteArray(BOOK_SIDE * BOOK_SIDE * 4)
                val dims = e.historyPreview(steps[index], BOOK_SIDE, raw)
                if (dims != null) {
                    val bitmap = Bitmap.createBitmap(dims.first, dims.second, Bitmap.Config.ARGB_8888)
                    bitmap.copyPixelsFromBuffer(ByteBuffer.wrap(raw, 0, dims.first * dims.second * 4))
                    bitmap.setHasAlpha(false)
                    frames += steps[index] to bitmap
                }
                view.post { renderStep(uri, title, steps, index + 1, frames) }
            } else {
                e.historyPreviewEnd()
                io.execute { writeBook(uri, title, steps, frames) }
            }
        }
    }

    private fun writeBook(uri: Uri, title: String, steps: List<Int>, frames: List<Pair<Int, Bitmap>>) {
        val written = ProcessBook.isComplete(steps, frames.map { it.first }) && runCatching {
            val palette = InnovationsController.extractSwatchesFromBitmap(frames.last().second, PALETTE_SIZE)
            checkNotNull(context.contentResolver.openOutputStream(uri)).use { out ->
                ProcessBook.write(
                    out,
                    title,
                    context.getString(R.string.aids_book_palette),
                    { context.getString(R.string.aids_book_step, it) },
                    frames,
                    palette,
                )
            }
        }.isSuccess
        if (!written) runCatching { DocumentsContract.deleteDocument(context.contentResolver, uri) }
        view.post {
            exportingBook = false
            frames.forEach { it.second.recycle() }
            if (written) fr.pilmil.esquisse.feedback.ReviewPrompt.exported(context)
            controller.onMessage(context.getString(if (written) R.string.aids_book_done else R.string.msg_action_failed))
        }
    }

    private companion object {
        const val BOOK_SIDE = 768
        const val PALETTE_SIZE = 8
    }
}
