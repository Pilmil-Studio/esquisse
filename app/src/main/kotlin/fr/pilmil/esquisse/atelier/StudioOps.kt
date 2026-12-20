package fr.pilmil.esquisse.atelier

import android.content.Context
import androidx.annotation.StringRes
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.AdjustV2
import fr.pilmil.esquisse.engine.EngineExtras
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.EsquisseFiles
import fr.pilmil.esquisse.engine.TextLayerInfo
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.LibraryRepository
import java.io.File
import kotlin.concurrent.thread

/** Ce qu'est un calque pour les réglages et le texte. */
enum class LayerKind { PIXELS, ADJUSTMENT, TEXT }

/**
 * Réglages v2, calques de réglage, calques texte rééditables, tampon de clonage, aperçu motif et opérations sur la
 * toile. Les appels au moteur passent par le thread de rendu, comme ceux de [AtelierController].
 */
class StudioOps(
    private val ctl: AtelierController,
    private val view: EsquisseCanvasView,
    private val context: Context,
    private val feuillet: FeuilletEntry,
) {
    /** Tampon de clonage actif : la brosse est le clone et l'appui long pose la source. */
    var cloneActive by mutableStateOf(false)
        private set
    var cloneAligned by mutableStateOf(true)
        private set
    var cloneSourceSet by mutableStateOf(false)
        private set
    var tileablePreview by mutableStateOf(false)
        private set

    /** Un aperçu de réglage est affiché sur le calque actif. */
    var adjustPreviewing by mutableStateOf(false)
        private set

    /** Ouvre l'outil Texte sur un calque texte existant. */
    var onEditText: (id: Int, info: TextLayerInfo) -> Unit = { _, _ -> }

    /** La taille de la toile a changé : l'écran doit se refermer, le moteur est recréé à la réouverture. */
    var onCanvasResized: () -> Unit = {}

    val canvasWidth: Int get() = view.canvasWidthPx
    val canvasHeight: Int get() = view.canvasHeightPx
    val canvasCenterX: Float get() = view.canvasWidthPx / 2f
    val canvasCenterY: Float get() = view.canvasHeightPx / 2f

    private fun str(id: Int) = context.getString(id)

    // ---- Réglages ----

    /** Aperçu sur le calque actif ; `null` (ou un réglage neutre) rend ses pixels au calque. */
    fun previewAdjust(a: AdjustV2?) {
        val shown = a?.takeUnless { it.isIdentity }
        adjustPreviewing = shown != null
        view.runOnEngine(redraw = true) { e ->
            val rc = e.adjustPreview(shown)
            if (rc < 0) view.post { ctl.reportError(rc) }
        }
    }

    fun commitAdjust(a: AdjustV2) {
        adjustPreviewing = false
        ctl.engineOp(success = R.string.fb_adjust_applied) { it.adjustV2Commit(a) }
    }

    /** Crée un calque de réglage au-dessus du calque actif ; [onCreated] reçoit son identifiant. */
    fun addAdjustLayer(a: AdjustV2, onCreated: (Int) -> Unit) {
        adjustPreviewing = false
        val active = ctl.activeLayerId
        view.runOnEngine(redraw = true) { e ->
            e.adjustPreview(null)
            val spot = LayerListModel.insertionAbove(e.nodes(), active).spot
            val id = e.adjustLayerAdd(spot.parentId, spot.index, a)
            view.post {
                if (id > 0) {
                    ctl.refreshLayers()
                    ctl.onSuccess(str(R.string.adjust_layer_created), true)
                    onCreated(id)
                } else {
                    ctl.reportError(id)
                }
            }
        }
    }

    fun setAdjustLayer(id: Int, a: AdjustV2) {
        view.runOnEngine(redraw = true) { e ->
            val rc = e.adjustLayerSet(id, a)
            if (rc < 0) view.post { ctl.reportError(rc) }
        }
    }

    /** Détermine si [id] est un calque de réglage ou un calque texte, avec ses réglages courants. */
    fun probeLayer(id: Int, onResult: (LayerKind, AdjustV2?, TextLayerInfo?) -> Unit) {
        view.runOnEngine { e ->
            val adjust = e.adjustLayerGet(id)
            val text = if (adjust == null) e.textLayerGet(id) else null
            val kind = when {
                adjust != null -> LayerKind.ADJUSTMENT
                text != null -> LayerKind.TEXT
                else -> LayerKind.PIXELS
            }
            view.post { onResult(kind, adjust, text) }
        }
    }

    // ---- Calques texte ----

    /** Copie la police livrée dans `fonts/` du dossier du document (le moteur l'y relit à chaque rendu). */
    private fun ensureFont(fontId: String): Boolean {
        val target = File(File(feuillet.dir, "fonts"), fontId)
        if (target.isFile && target.length() > 0L) return true
        return runCatching {
            target.parentFile?.mkdirs()
            context.assets.open("fonts/$fontId").use { input -> target.outputStream().use { input.copyTo(it) } }
            true
        }.getOrDefault(false)
    }

    fun addTextLayer(info: TextLayerInfo) {
        val active = ctl.activeLayerId
        thread(name = "esquisse-font") {
            if (!ensureFont(info.fontId)) {
                view.post { ctl.reportError(EsquisseConstants.ES_ERR_IO) }
                return@thread
            }
            view.post {
                ctl.engineOp { e ->
                    val spot = LayerListModel.insertionAbove(e.nodes(), active).spot
                    e.textLayerAdd(spot.parentId, spot.index, info)
                }
            }
        }
    }

    fun updateTextLayer(id: Int, info: TextLayerInfo) {
        thread(name = "esquisse-font") {
            if (!ensureFont(info.fontId)) {
                view.post { ctl.reportError(EsquisseConstants.ES_ERR_IO) }
                return@thread
            }
            view.post { ctl.engineOp { it.textLayerUpdate(id, info) } }
        }
    }

    // ---- Tampon de clonage ----

    fun toggleClone() {
        val next = !cloneActive
        cloneActive = next
        if (!next) clearCloneSource()
    }

    fun updateCloneAligned(aligned: Boolean) {
        cloneAligned = aligned
    }

    /** Retour du moteur après l'appui long qui pose la source. */
    fun onCloneSourceResult(rc: Int) {
        if (rc >= 0) {
            cloneSourceSet = true
            ctl.onMessage(str(R.string.clone_source_set))
        } else {
            ctl.reportError(rc)
        }
    }

    fun clearCloneSource() {
        cloneSourceSet = false
        view.runOnEngine { it.cloneClearSource() }
    }

    // ---- Aperçu motif raccordable ----

    fun updateTileablePreview(enabled: Boolean) {
        tileablePreview = enabled
        ctl.engineOp { it.setTileablePreview(enabled) }
    }

    // ---- Toile ----

    /** Cadre `[x, y, largeur, hauteur]` de la sélection, ou `null` sans sélection. */
    fun selectionBounds(onResult: (FloatArray?) -> Unit) {
        view.runOnEngine { e ->
            val b = FloatArray(4)
            val found = e.selectionBounds(b)
            view.post { onResult(if (found) b else null) }
        }
    }

    fun cropCanvas(x: Int, y: Int, width: Int, height: Int) =
        canvasOp(R.string.canvas_op_cropped) { it.canvasCrop(x, y, width, height) }

    fun resizeCanvas(width: Int, height: Int, anchor: Int, resample: Boolean) =
        canvasOp(R.string.canvas_op_resized) { it.canvasResize(width, height, anchor, resample) }

    fun flipCanvas(horizontal: Boolean) = canvasOp(R.string.canvas_op_flipped) {
        it.canvasTransform(if (horizontal) EngineExtras.CANVAS_FLIP_H else EngineExtras.CANVAS_FLIP_V)
    }

    fun rotateCanvas(clockwise: Boolean) = canvasOp(R.string.canvas_op_rotated) {
        it.canvasTransform(if (clockwise) EngineExtras.CANVAS_ROTATE_CW else EngineExtras.CANVAS_ROTATE_CCW)
    }

    /**
     * Opération sur la toile. Si la taille change, elle est enregistrée dans la fiche du feuillet et l'écran se
     * referme : le moteur de cet écran garde l'ancienne taille.
     */
    private fun canvasOp(@StringRes done: Int, op: (EsquisseEngine) -> Int) {
        view.runOnEngine(redraw = true) { e ->
            val rc = op(e)
            if (rc < 0) {
                view.post { ctl.reportError(rc) }
                return@runOnEngine
            }
            e.docCheckpoint()
            val size = EsquisseFiles.readDocSize(feuillet.dir.absolutePath)
            val changed = size != null && (size.first != view.canvasWidthPx || size.second != view.canvasHeightPx)
            if (size != null && changed) {
                LibraryRepository(context.filesDir).updateFeuilletSize(feuillet.carnetId, feuillet.meta.id, size.first, size.second)
            }
            view.post { if (changed) onCanvasResized() else ctl.onSuccess(str(done), true) }
        }
    }
}
