package fr.pilmil.esquisse.atelier

import android.content.Context
import android.net.Uri
import androidx.annotation.StringRes
import androidx.compose.runtime.getValue
import androidx.compose.ui.geometry.Offset
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.AdjustV2
import fr.pilmil.esquisse.engine.CloneSourceMode
import fr.pilmil.esquisse.engine.EngineExtras
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.EsquisseFiles
import fr.pilmil.esquisse.engine.LiquifyMode
import fr.pilmil.esquisse.engine.TextLayerInfo
import fr.pilmil.esquisse.engine.TileableMode
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.prefs.FontCatalog
import fr.pilmil.esquisse.prefs.FontImportResult
import fr.pilmil.esquisse.prefs.ImportedFont
import java.io.File
import java.io.InputStream
import kotlin.concurrent.thread

/** Ce qu'est un calque pour les réglages, le texte et le vectoriel. */
enum class LayerKind { PIXELS, ADJUSTMENT, TEXT, VECTOR }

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

    /** Calque choisi pour la source : `CloneSourceMode.ACTIVE_LAYER`, `VISIBLE_COMPOSITE` ou un identifiant. */
    var cloneLayerId by mutableStateOf(CloneSourceMode.ACTIVE_LAYER)
        private set

    /** L'image de référence comme source : sa copie masquée et sa place sur la toile. */
    val cloneReference = CloneReference(ctl, view, context, feuillet)

    var tileableMode by mutableStateOf(TileableMode.OFF)
        private set
    val tileablePreview: Boolean get() = tileableMode != TileableMode.OFF

    /** Session de fluidité ouverte : le mode Reconstruire peut revenir à l'état du calque à son ouverture. */
    var liquifySessionActive by mutableStateOf(false)
        private set

    /** Faux quand le calque est trop lourd pour garder sa référence en mémoire : le mode Reconstruire est sans effet. */
    var liquifyCanReconstruct by mutableStateOf(false)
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
        if (ctl.refuseLocked(ctl.activeLayerId)) {
            previewAdjust(null)
            return
        }
        adjustPreviewing = false
        ctl.engineOp(success = R.string.fb_adjust_applied) { it.adjustV2Commit(a) }
    }

    /** Crée un calque de réglage au-dessus du calque actif ; [onCreated] reçoit son identifiant. */
    fun addAdjustLayer(a: AdjustV2, onCreated: (Int) -> Unit) {
        adjustPreviewing = false
        val active = ctl.activeLayerId
        if (ctl.refuseInLockedGroup(active)) return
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
        if (ctl.refuseLocked(id)) return
        view.runOnEngine(redraw = true) { e ->
            val rc = e.adjustLayerSet(id, a)
            if (rc < 0) view.post { ctl.reportError(rc) }
        }
    }

    /** Détermine si [id] est un calque de réglage ou un calque texte, avec ses réglages courants. */
    fun probeLayer(id: Int, onResult: (LayerKind, AdjustV2?, TextLayerInfo?) -> Unit) {
        view.runOnEngine { e ->
            val node = e.nodes().firstOrNull { it.id == id }
            val isVec = node?.isVector == true
            val adjust = if (!isVec) e.adjustLayerGet(id) else null
            val text = if (!isVec && adjust == null) e.textLayerGet(id) else null
            val kind = when {
                isVec -> LayerKind.VECTOR
                adjust != null -> LayerKind.ADJUSTMENT
                text != null -> LayerKind.TEXT
                else -> LayerKind.PIXELS
            }
            view.post { onResult(kind, adjust, text) }
        }
    }

    // ---- Calques texte ----

    /** Polices importées par l'utilisateur, communes à tous les feuillets. */
    val fonts: FontCatalog by lazy { FontCatalog(File(context.filesDir, FontCatalog.DIR_NAME)) }

    /** Importe une police choisie avec le sélecteur système, hors du thread principal ; [onResult] revient dessus. */
    fun importFont(uri: Uri, onResult: (FontImportResult) -> Unit) {
        thread(name = "esquisse-font") {
            val result = fonts.importFromUri(context, uri)
            view.post { onResult(result) }
        }
    }

    fun listFonts(onResult: (List<ImportedFont>) -> Unit) {
        thread(name = "esquisse-font") {
            val found = fonts.list()
            view.post { onResult(found) }
        }
    }

    /** Retire une police du catalogue ; les feuillets qui s'en servent gardent leur copie. */
    fun deleteFont(id: String, onResult: (Boolean) -> Unit = {}) {
        thread(name = "esquisse-font") {
            val deleted = fonts.delete(id)
            view.post { onResult(deleted) }
        }
    }

    /**
     * Copie la police (importée ou livrée) dans `fonts/` du dossier du document, où le moteur la relit à chaque rendu.
     * Une copie déjà présente suffit : le feuillet reste modifiable après le retrait de la police du catalogue.
     */
    private fun ensureFont(fontId: String): File? =
        FontCatalog.copyInto(File(feuillet.dir, "fonts"), fontId) { openFont(fontId) }

    private fun openFont(fontId: String): InputStream =
        fonts.find(fontId)?.file?.inputStream() ?: context.assets.open("fonts/$fontId")

    /** Lit [prepare] sur un thread de travail puis appelle [use] sur le thread principal ; un échec est signalé. */
    private fun <T : Any> withFont(prepare: () -> T?, use: (T) -> Unit) {
        thread(name = "esquisse-font") {
            val ready = runCatching(prepare).getOrNull()
            view.post { if (ready != null) use(ready) else ctl.reportError(EsquisseConstants.ES_ERR_IO) }
        }
    }

    /** Octets d'une police importée ou livrée, pour un texte rendu directement dans les pixels. */
    internal fun withFontBytes(fontId: String, use: (ByteArray) -> Unit) =
        withFont({ openFont(fontId).use { it.readBytes() } }, use)

    fun addTextLayer(info: TextLayerInfo) {
        val active = ctl.activeLayerId
        if (ctl.refuseInLockedGroup(active)) return
        withFont({ ensureFont(info.fontId) }) {
            ctl.engineOp { e ->
                val spot = LayerListModel.insertionAbove(e.nodes(), active).spot
                e.textLayerAdd(spot.parentId, spot.index, info)
            }
        }
    }

    fun updateTextLayer(id: Int, info: TextLayerInfo) {
        if (ctl.refuseLocked(id)) return
        withFont({ ensureFont(info.fontId) }) { ctl.engineOp { it.textLayerUpdate(id, info) } }
    }

    // ---- Fluidité ----

    /** Ouverture de l'outil : l'état du calque actif devient la référence du mode Reconstruire. */
    fun beginLiquifySession() {
        liquifySessionActive = true
        view.runOnEngine { ensureLiquifySession(it) }
    }

    /** Fermeture de l'outil : libère la référence. */
    fun endLiquifySession() {
        if (!liquifySessionActive) return
        liquifySessionActive = false
        liquifyCanReconstruct = false
        view.runOnEngine { it.liquifyEndSession() }
    }

    /** Le moteur perd la référence en changeant de calque ou en annulant : elle est reprise avant le trait suivant. */
    private fun ensureLiquifySession(e: EsquisseEngine) {
        if (e.liquifySessionCurrent) return
        val ok = e.liquifyBeginSession() == EsquisseConstants.ES_OK
        view.post { liquifyCanReconstruct = ok && liquifySessionActive }
    }

    /** [mode] : code d'un [LiquifyMode]. Hors session, Reconstruire ne ferait rien : l'appel est ignoré. */
    internal fun liquifyStroke(mode: Int, radiusPx: Float, strength: Float, xy: FloatArray, nPoints: Int) {
        val known = LiquifyMode.fromCode(mode) ?: return ctl.reportError(EsquisseConstants.ES_ERR_ARGUMENT)
        val inSession = liquifySessionActive
        if (known.needsSession && !inSession) return
        ctl.engineOp { e ->
            if (inSession) ensureLiquifySession(e)
            e.liquifyStroke(mode, radiusPx, strength, xy, nPoints)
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
        reapplyCloneSource(aligned = aligned)
    }

    /** [layerId] : voir [CloneSourceMode] ; un calque absent de l'arbre revient au calque actif. */
    fun selectCloneLayer(layerId: Int) {
        cloneLayerId = CloneSourceMode.resolveLayerId(layerId, ctl.nodes.map { it.id })
        reapplyCloneSource(layerId = cloneLayerId)
    }

    /** Réglage à donner à `EsquisseCanvasView.cloneSource`. */
    fun cloneSourceMode(): CloneSourceMode = CloneSourceMode(
        CloneSourceMode.resolveLayerId(cloneLayerId, ctl.nodes.map { it.id }),
        cloneAligned,
        fromReference = cloneFromReference,
    )

    val cloneFromReference: Boolean get() = cloneReference.layerId > 0 && cloneLayerId == cloneReference.layerId

    /** La source suivante se choisit dans l'image de référence. */
    fun selectCloneReference() {
        view.onCloneNeedsReference = { ctl.onMessage(str(R.string.clone_hint_reference)) }
        cloneReference.prepare { id ->
            clearCloneSource()
            cloneLayerId = id
        }
    }

    /** Le repère de la source a été déplacé : bornée à la toile. */
    fun moveCloneSource(x: Float, y: Float) {
        val inside = x.coerceIn(0f, view.canvasWidthPx - 1f) to y.coerceIn(0f, view.canvasHeightPx - 1f)
        view.placeCloneSource(inside.first, inside.second, cloneSourceMode())
    }

    /** Position du repère dans l'image de référence, ou null si la source est ailleurs. */
    fun cloneSourceInReference(): Offset? {
        if (view.cloneSource?.fromReference != true) return null
        val (x, y) = view.cloneSourcePoint ?: return null
        val (fx, fy) = cloneReference.rect?.toFraction(x, y) ?: return null
        return Offset(fx, fy)
    }

    /** Appui long dans l'image de référence, en fractions de l'image ; faux s'il reste à la pipette. */
    fun pickCloneFromReference(fx: Float, fy: Float): Boolean {
        if (view.cloneSource?.fromReference != true) return false
        val (x, y) = cloneReference.rect?.toCanvas(fx, fy) ?: return false
        view.placeCloneSource(x, y, cloneSourceMode())
        return true
    }

    /** Une source déjà posée garde son point et prend le nouveau réglage. */
    private fun reapplyCloneSource(layerId: Int? = null, aligned: Boolean? = null) {
        if (cloneSourceSet) view.reapplyCloneSource(layerId, aligned) { rc -> if (rc < 0) ctl.reportError(rc) }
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
        view.clearCloneSource()
    }

    // ---- Aperçu motif raccordable ----

    fun updateTileablePreview(enabled: Boolean) = selectTileableMode(TileableMode.of(enabled))

    fun selectTileableMode(mode: TileableMode) {
        tileableMode = mode
        ctl.engineOp { it.setTileablePreview(mode) }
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
                view.post {
                    if (rc == EsquisseConstants.ES_ERR_UNSUPPORTED) ctl.onWarning(str(R.string.canvas_op_blocked))
                    else ctl.reportError(rc)
                }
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
