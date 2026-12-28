package fr.pilmil.esquisse.atelier

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Rect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.reference.ReferenceImageStore
import java.nio.ByteBuffer
import kotlin.concurrent.thread

/**
 * L'image de référence comme source du tampon de clonage. Le moteur n'échantillonne que des calques : la référence est
 * copiée, à la demande seulement, dans un calque masqué. Le journal la rejoue alors comme un import.
 */
class CloneReference(
    private val ctl: AtelierController,
    private val view: EsquisseCanvasView,
    private val context: Context,
    private val feuillet: FeuilletEntry,
) {
    /** Calque masqué qui porte la copie ; 0 tant qu'il n'y en a pas. */
    var layerId by mutableIntStateOf(0)
        private set
    var rect by mutableStateOf<CloneReferenceRect?>(null)
        private set

    private var stamp = 0L
    private var preparing = false

    /** Appelle [onReady] avec le calque source, en le créant si l'image a changé ou si le calque a disparu. */
    fun prepare(onReady: (Int) -> Unit) {
        val file = ReferenceImageStore.file(feuillet.dir)
        if (!file.isFile) {
            ctl.onWarning(context.getString(R.string.clone_reference_missing))
            return
        }
        val modified = file.lastModified()
        if (modified == stamp && ctl.nodes.any { it.id == layerId }) {
            onReady(layerId)
            return
        }
        if (preparing) return
        preparing = true
        val canvasW = view.canvasWidthPx
        val canvasH = view.canvasHeightPx
        thread {
            val copy = runCatching { rasterize(canvasW, canvasH) }.getOrNull()
            view.post {
                preparing = false
                if (copy == null) {
                    ctl.reportError(EsquisseConstants.ES_ERR_IO)
                } else {
                    import(copy.first, copy.second, modified, onReady)
                }
            }
        }
    }

    private fun rasterize(canvasW: Int, canvasH: Int): Pair<ByteBuffer, CloneReferenceRect>? {
        val image = ReferenceImageStore.load(feuillet.dir, ReferenceImageStore.MAX_SIDE) ?: return null
        val rect = CloneReferenceRect.fit(image.width, image.height, canvasW, canvasH)
        val page = Bitmap.createBitmap(canvasW, canvasH, Bitmap.Config.ARGB_8888)
        val target = Rect(rect.left, rect.top, rect.left + rect.width, rect.top + rect.height)
        Canvas(page).drawBitmap(image, null, target, Paint(Paint.FILTER_BITMAP_FLAG))
        image.recycle()
        // Image opaque sur fond transparent : prémultiplié et non prémultiplié donnent les mêmes octets.
        val buffer = ByteBuffer.allocateDirect(canvasW * canvasH * 4)
        page.copyPixelsToBuffer(buffer)
        page.recycle()
        buffer.rewind()
        return buffer to rect
    }

    private fun import(buffer: ByteBuffer, placed: CloneReferenceRect, modified: Long, onReady: (Int) -> Unit) {
        val active = ctl.activeLayerId
        val previous = layerId
        val name = context.getString(R.string.clone_reference_layer)
        // Message sans bouton « Annuler » : la copie prend plusieurs étapes d'historique.
        ctl.engineOp { e ->
            if (previous > 0 && e.nodes().any { it.id == previous }) e.layerRemove(previous)
            val id = e.importImage(buffer, view.canvasWidthPx, view.canvasHeightPx, EsquisseConstants.IMPORT_NORMAL)
            if (id > 0) {
                hideOnTop(e, id, name)
                e.layerSetActive(active)
                view.post {
                    layerId = id
                    rect = placed
                    stamp = modified
                    ctl.onMessage(context.getString(R.string.clone_reference_added))
                    onReady(id)
                }
            }
            id
        }
    }

    /** En haut de la racine : un calque intercalé couperait l'écrêtage de ceux qui suivent le calque actif. */
    private fun hideOnTop(e: EsquisseEngine, id: Int, name: String) {
        e.layerSetName(id, name)
        e.layerSetProps(id, 1f, EsquisseConstants.BLEND_NORMAL, false, false, false)
        val tree = e.nodes()
        val top = LayerListModel.topSpot(tree, 0, id)
        if (LayerListModel.isCurrentSpot(tree, id, top)) return
        if (LayerListModel.find(tree, id)?.parentId == 0) e.layerMove(id, top.index) else e.layerReparent(id, 0, top.index)
    }
}
