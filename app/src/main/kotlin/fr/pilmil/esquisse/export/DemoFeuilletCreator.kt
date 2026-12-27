package fr.pilmil.esquisse.export

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import fr.pilmil.esquisse.atelier.WorkspaceMode
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.LibraryRepository
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** Descripteur d'un calque d'exemple (ordre du bas vers le haut). */
data class DemoLayerSpec(
    val name: String,
    val opacity: Float = 1f,
)

/** Abstraction testable sans bibliothèque native pour écrire les 3 calques d'exemple. */
fun interface DemoDocumentWriter {
    fun write(dir: File, widthPx: Int, heightPx: Int, layers: List<DemoLayerSpec>)
}

/**
 * Crée un feuillet d'exemple à 3 calques (Couleurs, Croquis, Encrage) lors du premier lancement
 * si la bibliothèque est vide, sans jamais écraser des carnets existants.
 */
object DemoFeuilletCreator {
    const val DEFAULT_WIDTH_PX = 1200
    const val DEFAULT_HEIGHT_PX = 1600

    fun ensureDemoIfLibraryEmpty(
        repository: LibraryRepository,
        writer: DemoDocumentWriter,
        carnetTitle: String,
        feuilletTitle: String,
        layerColorsName: String,
        layerSketchName: String,
        layerInkName: String,
        widthPx: Int = DEFAULT_WIDTH_PX,
        heightPx: Int = DEFAULT_HEIGHT_PX,
    ): FeuilletEntry? {
        if (repository.listCarnets().isNotEmpty()) return null
        val carnet = repository.createCarnet(carnetTitle)
        // Brouillon masqué : un échec ou un arrêt brutal ne laisse pas d'exemple vide dans la galerie.
        val draft = repository.prepareImportedPage(carnet.meta.id, feuilletTitle, widthPx, heightPx) ?: return null

        val specs = listOf(
            DemoLayerSpec(name = layerColorsName, opacity = 1f),
            DemoLayerSpec(name = layerSketchName, opacity = 0.6f),
            DemoLayerSpec(name = layerInkName, opacity = 1f),
        )
        var sheet: FeuilletEntry? = null
        try {
            writer.write(draft.dir, draft.meta.widthPx, draft.meta.heightPx, specs)
            sheet = repository.publishImportedPage(draft)
        } finally {
            if (sheet == null) repository.discardImportedPage(draft)
        }
        if (sheet == null) return null
        repository.saveFeuilletWorkspaceMode(sheet.dir, WorkspaceMode.ATELIER)
        return repository.findFeuillet(sheet.carnetId, sheet.meta.id) ?: sheet
    }
}

/** Implémentation headless via [EsquisseEngine] : 3 calques en pixels, sous le calque vide que le moteur crée à l'ouverture. */
class HeadlessDemoWriter(
    private val engineBudgetBytes: Long,
) : DemoDocumentWriter {
    override fun write(dir: File, widthPx: Int, heightPx: Int, layers: List<DemoLayerSpec>) {
        val w = widthPx.coerceAtLeast(1)
        val h = heightPx.coerceAtLeast(1)
        val engine = EsquisseEngine(engineBudgetBytes, w, h, 1f, headless = true)
        try {
            if (!engine.isCreated) throw IOException("Moteur indisponible")
            checkRc("ouverture", engine.docOpen(dir.absolutePath))
            layers.forEachIndexed { index, spec ->
                val bmp = renderLayerBitmap(index, w, h)
                try {
                    val buf = straightPixels(bmp)
                    val layerId = checkRc("import calque $index", engine.importImage(buf, w, h, EsquisseConstants.IMPORT_NORMAL))
                    checkRc("ordre calque $index", engine.layerMove(layerId, index))
                    checkRc("nom calque $index", engine.layerSetName(layerId, spec.name))
                    if (spec.opacity < 0.999f) {
                        checkRc(
                            "opacité calque $index",
                            engine.layerSetProps(
                                id = layerId,
                                opacity = spec.opacity,
                                blendMode = EsquisseConstants.BLEND_NORMAL,
                                visible = true,
                                alphaLock = false,
                                clip = false,
                            ),
                        )
                    }
                } finally {
                    bmp.recycle()
                }
            }
            checkRc("enregistrement", engine.docClose())
        } finally {
            engine.destroy()
        }
    }

    /** `importImage` attend des couleurs non prémultipliées, que `copyPixelsToBuffer` ne donne pas pour un bitmap dessiné. */
    private fun straightPixels(bmp: Bitmap): ByteBuffer {
        val buf = ByteBuffer.allocateDirect(bmp.width * bmp.height * 4).order(ByteOrder.BIG_ENDIAN)
        val row = IntArray(bmp.width)
        for (y in 0 until bmp.height) {
            bmp.getPixels(row, 0, bmp.width, 0, y, bmp.width, 1)
            for (argb in row) buf.putInt((argb shl 8) or (argb ushr 24))
        }
        buf.rewind()
        return buf
    }

    private fun renderLayerBitmap(index: Int, w: Int, h: Int): Bitmap {
        val bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bmp)
        val wf = w.toFloat()
        val hf = h.toFloat()
        val paint = Paint(Paint.ANTI_ALIAS_FLAG)
        when (index) {
            0 -> {
                // Couleurs : soleil chaud et collines douces.
                paint.style = Paint.Style.FILL
                paint.color = Color.argb(190, 242, 198, 122)
                canvas.drawCircle(wf * 0.68f, hf * 0.28f, wf * 0.14f, paint)

                val hillBack = Path().apply {
                    moveTo(0f, hf * 0.68f)
                    quadTo(wf * 0.35f, hf * 0.50f, wf * 0.72f, hf * 0.64f)
                    quadTo(wf * 0.88f, hf * 0.70f, wf, hf * 0.62f)
                    lineTo(wf, hf)
                    lineTo(0f, hf)
                    close()
                }
                paint.color = Color.argb(180, 150, 184, 168)
                canvas.drawPath(hillBack, paint)

                val hillFront = Path().apply {
                    moveTo(0f, hf * 0.76f)
                    quadTo(wf * 0.45f, hf * 0.66f, wf, hf * 0.78f)
                    lineTo(wf, hf)
                    lineTo(0f, hf)
                    close()
                }
                paint.color = Color.argb(200, 102, 146, 132)
                canvas.drawPath(hillFront, paint)
            }
            1 -> {
                // Croquis : repères de construction bleu crayon.
                paint.style = Paint.Style.STROKE
                paint.strokeCap = Paint.Cap.ROUND
                paint.strokeWidth = (wf * 0.004f).coerceAtLeast(3f)
                paint.color = Color.argb(170, 74, 118, 178)
                canvas.drawCircle(wf * 0.68f, hf * 0.28f, wf * 0.155f, paint)
                canvas.drawLine(wf * 0.12f, hf * 0.60f, wf * 0.88f, hf * 0.60f, paint)
                canvas.drawOval(wf * 0.24f, hf * 0.42f, wf * 0.52f, hf * 0.72f, paint)
            }
            else -> {
                // Encrage : trait d'encre net (cabane et collines).
                paint.style = Paint.Style.STROKE
                paint.strokeCap = Paint.Cap.ROUND
                paint.strokeJoin = Paint.Join.ROUND
                paint.strokeWidth = (wf * 0.006f).coerceAtLeast(4f)
                paint.color = Color.argb(245, 36, 32, 28)

                val ridge = Path().apply {
                    moveTo(wf * 0.04f, hf * 0.67f)
                    quadTo(wf * 0.35f, hf * 0.50f, wf * 0.72f, hf * 0.64f)
                    quadTo(wf * 0.88f, hf * 0.70f, wf * 0.96f, hf * 0.62f)
                }
                canvas.drawPath(ridge, paint)

                // Petite silhouette de maison sur la colline.
                val cabin = Path().apply {
                    moveTo(wf * 0.30f, hf * 0.57f)
                    lineTo(wf * 0.38f, hf * 0.48f)
                    lineTo(wf * 0.46f, hf * 0.57f)
                    moveTo(wf * 0.32f, hf * 0.56f)
                    lineTo(wf * 0.32f, hf * 0.69f)
                    lineTo(wf * 0.44f, hf * 0.69f)
                    lineTo(wf * 0.44f, hf * 0.56f)
                }
                canvas.drawPath(cabin, paint)
            }
        }
        return bmp
    }

    private fun checkRc(step: String, rc: Int): Int {
        if (rc < 0) throw IOException("Démo, $step : code $rc")
        return rc
    }
}
