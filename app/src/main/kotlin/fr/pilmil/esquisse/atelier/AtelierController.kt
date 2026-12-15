package fr.pilmil.esquisse.atelier

import android.content.Context
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import android.provider.DocumentsContract
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.core.content.FileProvider
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.backup.JournalArchiveException
import fr.pilmil.esquisse.backup.JournalArchiveWriter
import fr.pilmil.esquisse.backup.journalArchiveErrorRes
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.EngineLayer
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.HistoryMarker
import fr.pilmil.esquisse.export.BandSource
import fr.pilmil.esquisse.export.ExportPaper
import fr.pilmil.esquisse.export.HeadlessSheetBands
import fr.pilmil.esquisse.export.MediaStoreSaver
import fr.pilmil.esquisse.export.PdfNotebookExporter
import fr.pilmil.esquisse.export.PdfSheetInput
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.LayerFolder
import fr.pilmil.esquisse.library.PaperTexture
import fr.pilmil.esquisse.library.groupHiddenLayerIds
import fr.pilmil.esquisse.prefs.UserPrefsData
import fr.pilmil.esquisse.timelapse.TimelapseEncoder
import fr.pilmil.esquisse.timelapse.TimelapseFrameSource
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.File
import java.nio.ByteBuffer
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference
import kotlin.math.max
import kotlin.math.roundToInt

/** Réglages du remplissage (outil « un tap remplit »). */
data class FillSettings(
    val tolerance: Float = 0.15f,
    val gapPx: Int = 0,
    val referenceAll: Boolean = false,
)

enum class ExportFormat(val ext: String, val mime: String) {
    ORA("ora", "image/openraster"),
    PSD("psd", "image/vnd.adobe.photoshop"),
    PNG("png", "image/png"),
    JPG("jpg", "image/jpeg"),
}

/** Export prêt dans le cache, en attente du choix Enregistrer / Partager. */
class PendingExport(val file: File, val mime: String)

/**
 * Passerelle entre l'interface Atelier et le moteur. Tous les appels au moteur passent par le thread de rendu
 * ([EsquisseCanvasView.runOnEngine]) ; les résultats reviennent sur le thread principal.
 * Une fonction qui renvoie ES_ERR_UNSUPPORTED affiche « pas encore disponible » sans rien casser.
 */
class AtelierController(
    private val view: EsquisseCanvasView,
    private val context: Context,
    private val feuillet: FeuilletEntry,
    private val sheetOps: SheetOps,
) {
    // ---- État observé par l'interface ----
    var layers by mutableStateOf<List<EngineLayer>>(emptyList())
        private set
    var activeLayerId by mutableStateOf(-1)
        private set

    var referenceLayerId by mutableStateOf(-1)
        private set
    val thumbs = mutableStateMapOf<Int, Bitmap>()
    var historyCount by mutableStateOf(0)
        private set
    var historyMarkers by mutableStateOf<List<HistoryMarker>>(emptyList())
        private set
    var busyLabel by mutableStateOf<String?>(null)
        private set
    var display by mutableStateOf(DisplayOptions())
        private set
    var pendingExport by mutableStateOf<PendingExport?>(null)
        private set

    /** Message court affiché par l'écran (toast). */
    var onMessage: (String) -> Unit = {}

    /** Action réussie : confirmation animée ; [undoable] propose « Annuler » (l'action est dans l'historique). */
    var onSuccess: (text: String, undoable: Boolean) -> Unit = { t, _ -> onMessage(t) }

    /** Action refusée (calque verrouillé…) : avertissement. */
    var onWarning: (String) -> Unit = { onMessage(it) }

    /** Seuil d'un glissement franchi (glisser une ligne au-delà du point où l'action se déclenche) : vibration. */
    var onSwipeThreshold: () -> Unit = {}

    /** Prise (true) et dépose (false) d'un élément déplacé (calque) : vibration. */
    var onDragFeedback: (Boolean) -> Unit = {}

    /** Ouvre un feuillet créé par l'Atelier (variante, importation). */
    var onOpenSheet: (FeuilletEntry) -> Unit = {}

    private val cancelFlag = AtomicBoolean(false)
    private val refreshQueued = AtomicBoolean(false)
    private var paperArgb = feuillet.meta.paperColorArgb
    private var stringPullDp = 0f
    private var quickShape = true
    private var stabilizationPct = 25f
    private var shadingOn = false
    private var shadingAngleDeg = UserPrefsData.DEFAULT_SHADING_ANGLE_DEG

    private fun str(id: Int) = context.getString(id)

    private fun report(rc: Int) {
        when {
            rc >= 0 -> Unit
            rc == EsquisseConstants.ES_ERR_UNSUPPORTED -> onMessage(str(R.string.msg_not_available))
            else -> onMessage(str(R.string.msg_action_failed))
        }
    }

    private fun postMain(block: () -> Unit) {
        view.post(block)
    }

    // ---- Réglages du moteur ----

    private fun applyTo(e: EsquisseEngine) {
        val (cx, cy) = display.resolvedCenter(e.canvasWidth, e.canvasHeight)
        e.setSymmetry(display.symmetryMode, cx, cy, display.radialCount)
        e.setPresentOptions(
            paperArgb, paperGrain, display.grayscale, display.gridType, display.gridSpacing,
            DisplayOptions.GRID_COLOR_ARGB,
        )
        e.setInputOptions(stringPullDp, quickShape)
        e.setStabilization(stabilizationPct / 100f)
        e.setShading(shadingOn, UserPrefsData.shadingAngleRad(shadingAngleDeg))
    }

    /** À appeler une fois à la création : le moteur reçoit les réglages après chaque initialisation du rendu. */
    fun install(initial: DisplayOptions, paper: Int, pullDp: Float, quick: Boolean, stabilization: Float) {
        display = initial
        paperArgb = paper
        stringPullDp = pullDp
        quickShape = quick
        stabilizationPct = stabilization
        view.mirror = initial.mirror
        val setup: (EsquisseEngine) -> Unit = { e ->
            applyTo(e)
            e.layerSetGroupHidden(hiddenFolderLayerIds)
        }
        view.engineSetup = setup
        view.runOnEngine(redraw = true, block = setup)
        refreshLayers()
    }

    fun applyDisplay(options: DisplayOptions) {
        display = options
        view.mirror = options.mirror
        view.runOnEngine(redraw = true) { applyTo(it) }
    }

    private val repo by lazy { LibraryRepository(context.filesDir) }
    private val initialMeta by lazy { repo.readFeuilletMeta(feuillet.dir) }

    // ---- Texture du papier (par feuillet) ----

    var paperTexture by mutableStateOf(PaperTexture.fromCode(initialMeta.paperTexture))
        private set

    var paperGrain by mutableStateOf(
        if (initialMeta.paperGrain >= 0f) initialMeta.paperGrain else DisplayOptions.PAPER_GRAIN,
    )
        private set

    fun resetPaperGrain() = selectPaperTexture(PaperTexture.DRAWING)

    fun selectPaperTexture(t: PaperTexture) {
        paperTexture = t
        setPaperGrain(t.grain, persist = true)
    }

    fun setPaperGrain(grain: Float, persist: Boolean) {
        paperGrain = grain.coerceIn(0f, PaperTexture.MAX_GRAIN)
        view.runOnEngine(redraw = true) { applyTo(it) }
        if (persist) {
            val dir = feuillet.dir
            val g = paperGrain
            val code = paperTexture.code
            ioScope.launch { runCatching { repo.saveFeuilletPaper(dir, g, code) } }
        }
    }

    fun setPaper(argb: Int) {
        paperArgb = argb
        view.runOnEngine(redraw = true) { applyTo(it) }
    }

    fun hasStabilization(pct: Float): Boolean = stabilizationPct == pct

    fun setInputOptions(pullDp: Float, quick: Boolean, stabilization: Float) {
        stringPullDp = pullDp
        quickShape = quick
        stabilizationPct = stabilization
        view.runOnEngine {
            it.setInputOptions(pullDp, quick)
            it.setStabilization(stabilization / 100f)
        }
    }

    /** Mode ombrage (coucher la mine au doigt) : appliqué tout de suite et réappliqué après chaque initialisation. */
    fun setShading(on: Boolean, angleDeg: Float) {
        shadingOn = on
        shadingAngleDeg = angleDeg
        view.runOnEngine { it.setShading(on, UserPrefsData.shadingAngleRad(angleDeg)) }
    }

    // ---- Calques ----

    /** Relit la liste et les miniatures sur le thread de rendu, sans bloquer l'interface. */
    fun refreshLayers(withThumbs: Boolean = true) {
        if (!refreshQueued.compareAndSet(false, true)) return
        view.runOnEngine { e ->
            refreshQueued.set(false)
            val list = e.layers()
            val count = e.historyCount()
            val bufs = HashMap<Int, Bitmap>()
            if (withThumbs) {
                val raw = ByteArray(THUMB_SIDE * THUMB_SIDE * 4)
                for (l in list) {
                    val dims = e.layerThumbnail(l.id, THUMB_SIDE, raw) ?: continue
                    val px = IntArray(dims.first * dims.second)
                    for (i in px.indices) {
                        val o = i * 4
                        px[i] = ((raw[o + 3].toInt() and 0xFF) shl 24) or ((raw[o].toInt() and 0xFF) shl 16) or
                            ((raw[o + 1].toInt() and 0xFF) shl 8) or (raw[o + 2].toInt() and 0xFF)
                    }
                    bufs[l.id] = Bitmap.createBitmap(px, dims.first, dims.second, Bitmap.Config.ARGB_8888)
                }
            }
            postMain {
                layers = list
                historyCount = max(count, 0)
                if (activeLayerId !in list.map { it.id }) activeLayerId = list.lastOrNull()?.id ?: -1
                thumbs.keys.retainAll(list.map { it.id }.toSet())
                bufs.forEach { (id, bmp) -> thumbs[id] = bmp }
            }
        }
    }

    private fun layerOp(
        redraw: Boolean = true,
        @androidx.annotation.StringRes success: Int = 0,
        undoable: Boolean = true,
        op: (EsquisseEngine) -> Int,
    ) {
        view.runOnEngine(redraw) { e ->
            val rc = op(e)
            if (rc < 0) {
                postMain { report(rc) }
            } else if (success != 0) {
                postMain { onSuccess(str(success), undoable) }
            }
        }
        refreshQueued.set(false)
        refreshLayers()
    }

    fun addLayer(folderId: String? = null) {
        val activeId = activeLayerId
        layerOp(success = R.string.fb_layer_added) { e ->
            val list = e.layers()
            val activeIdx = list.indexOfFirst { it.id == activeId }.let { if (it < 0) list.size - 1 else it }
            val rc = e.layerAdd(LayerListModel.insertAbove(activeIdx, list.size))
            if (rc > 0) {
                e.layerSetActive(rc)
                postMain {
                    activeLayerId = rc
                    if (folderId != null) moveLayerToFolder(rc, folderId)
                }
            }
            rc
        }
    }

    fun removeLayer(id: Int) {
        if (layers.size <= 1 || layers.none { it.id == id }) return
        layerOp(success = R.string.fb_layer_deleted) { e ->
            val layerIds = e.layers().map { it.id }
            val rc = e.layerRemove(id)
            if (rc >= 0) {
                postMain { activeLayerId = LayerListModel.activeAfterRemove(layerIds, activeLayerId, id) }
            }
            rc
        }
    }

    fun selectLayer(id: Int) {
        activeLayerId = id
        view.runOnEngine { it.layerSetActive(id) }
    }

    fun updateLayer(layer: EngineLayer) {
        layers = layers.map { if (it.id == layer.id) layer else it }
        layerOp { e ->
            e.layerSetProps(layer.id, layer.opacity, layer.blendMode, layer.visible, layer.alphaLock, layer.clip)
        }
    }

    fun setLayerOpacity(id: Int, opacity: Float) {
        layerOp { e ->
            val layer = e.layers().firstOrNull { it.id == id } ?: return@layerOp EsquisseConstants.ES_ERR_ARGUMENT
            if (layer.opacity == opacity) return@layerOp EsquisseConstants.ES_OK
            e.layerSetProps(id, opacity, layer.blendMode, layer.visible, layer.alphaLock, layer.clip)
        }
    }

    fun renameLayer(id: Int, name: String) {
        val clean = name.trim().take(60)
        if (clean.isEmpty()) return
        layers = layers.map { if (it.id == id) it.copy(name = clean) else it }
        layerOp(redraw = false) { it.layerSetName(id, clean) }
    }

    /** Glisser-déposer : [from] et [to] sont des indices d'affichage (0 = haut). */
    fun moveLayer(from: Int, to: Int) {
        val display = layers.asReversed()
        if (from !in display.indices || from == to) return
        val id = display[from].id
        val target = LayerListModel.moveTarget(display.size, from, to)
        layers = LayerListModel.reordered(display, from, to).asReversed()
        layerOp { it.layerMove(id, target) }
    }

    fun duplicateLayer(id: Int) {
        layerOp(success = R.string.fb_layer_duplicated) { e ->
            val copyId = e.layerDuplicate(id)
            if (copyId > 0) {
                postMain {
                    val folder = layerFolders.firstOrNull { id in it.layerIds }
                    if (folder != null) moveLayerToFolder(copyId, folder.id)
                }
            }
            copyId
        }
    }

    fun setLayerMask(id: Int, fromSelection: Boolean) {
        if (fromSelection && isLocked(id)) {
            onWarning(str(R.string.fb_layer_is_locked))
            return
        }
        val message = if (fromSelection) R.string.fb_layer_mask_created else R.string.fb_layer_mask_removed
        layerOp(success = message) { it.layerSetMask(id, fromSelection) }
    }

    fun mergeLayerDown(id: Int) {
        layerOp(success = R.string.fb_layer_merged) { it.layerMergeDown(id) }
    }

    fun clearLayer(id: Int) {
        if (id in lockedLayers) {
            onWarning(str(R.string.fb_layer_is_locked))
            return
        }
        layerOp(success = R.string.fb_layer_cleared) { it.layerClear(id) }
    }

    fun flipLayer(id: Int, horizontal: Boolean) {
        layerOp(success = R.string.fb_layer_flipped) { it.layerFlip(id, horizontal) }
    }

    fun toggleReferenceLayer(id: Int) {
        val next = if (referenceLayerId == id) -1 else id
        referenceLayerId = next
        layerOp(redraw = false) { it.setReferenceLayer(next) }
    }

    fun adjustActiveLayer(
        hueDeg: Float,
        saturation: Float,
        lightness: Float,
        contrast: Float,
        blurPx: Float,
    ) {
        layerOp(success = R.string.fb_adjust_applied) { it.adjustCommit(hueDeg, saturation, lightness, contrast, blurPx) }
    }

    // ---- Verrou par calque et masquage dans le timelapse (retours d'essai) ----

    private val ioScope = CoroutineScope(SupervisorJob() + Dispatchers.IO)

    /** Calques verrouillés : aucun trait, gomme ni remplissage (en plus du verrou alpha). */
    var lockedLayers by mutableStateOf(feuillet.meta.lockedLayers.toSet())
        private set

    /** Calques absents du timelapse MP4. */
    var timelapseHiddenLayers by mutableStateOf(feuillet.meta.timelapseHiddenLayers.toSet())
        private set

    private val folderWriteLock = Mutex()

    var layerFolders by mutableStateOf(initialMeta.layerFolders)
        private set

    @Volatile private var hiddenFolderLayerIds = layerFolders.groupHiddenLayerIds()

    fun toggleLayerFolderVisibility(id: String) {
        saveLayerFolders(layerFolders.map { if (it.id == id) it.copy(hidden = !it.hidden) else it })
    }

    fun createLayerFolder(name: String): String? {
        val clean = name.trim().take(60)
        if (clean.isEmpty()) return null
        val id = java.util.UUID.randomUUID().toString()
        saveLayerFolders(layerFolders + LayerFolder(id, clean, emptyList()))
        return id
    }

    fun renameLayerFolder(id: String, name: String) {
        val clean = name.trim().take(60)
        if (clean.isNotEmpty()) saveLayerFolders(layerFolders.map { if (it.id == id) it.copy(name = clean) else it })
    }

    fun copyFolderComposite(folder: LayerFolder, opacity: Float, blendMode: Int) {
        val members = layers.filter { it.id in folder.layerIds }.map { it.id }.toIntArray()
        layerOp(success = R.string.fb_folder_composite) { it.layerCopyGroup(members, folder.name, opacity, blendMode) }
    }

    fun removeLayerFolder(id: String) {
        saveLayerFolders(layerFolders.filterNot { it.id == id })
    }

    fun moveLayerToFolder(layerId: Int, folderId: String?) {
        if (folderId != null && layerFolders.none { it.id == folderId }) return
        saveLayerFolders(layerFolders.map { folder ->
            val members = folder.layerIds - layerId
            folder.copy(layerIds = if (folder.id == folderId) members + layerId else members)
        })
    }

    private fun saveLayerFolders(folders: List<LayerFolder>) {
        if (folders == layerFolders) return
        layerFolders = folders
        val hidden = folders.groupHiddenLayerIds()
        if (!hiddenFolderLayerIds.contentEquals(hidden)) {
            hiddenFolderLayerIds = hidden
            view.runOnEngine(redraw = true) { e ->
                val rc = e.layerSetGroupHidden(hidden)
                if (rc < 0) postMain { report(rc) }
            }
        }
        ioScope.launch(start = CoroutineStart.UNDISPATCHED) {
            folderWriteLock.withLock {
                withContext(Dispatchers.IO) { repo.saveLayerFolders(feuillet.dir, folders) }
            }
        }
    }

    val activeLayerLocked: Boolean get() = activeLayerId in lockedLayers

    fun isLocked(id: Int): Boolean = id in lockedLayers

    fun toggleLayerLock(id: Int) {
        val nowLocked = id !in lockedLayers
        lockedLayers = if (nowLocked) lockedLayers + id else lockedLayers - id
        saveLayerFlags()
        onSuccess(str(if (nowLocked) R.string.fb_layer_locked else R.string.fb_layer_unlocked), false)
    }

    fun toggleTimelapseHidden(id: Int) {
        val hide = id !in timelapseHiddenLayers
        timelapseHiddenLayers = if (hide) timelapseHiddenLayers + id else timelapseHiddenLayers - id
        saveLayerFlags()
        onSuccess(str(if (hide) R.string.fb_layer_timelapse_hidden else R.string.fb_layer_timelapse_shown), false)
    }

    /** Refus d'une action sur le calque actif verrouillé : avertit et renvoie true. */
    fun refuseIfLocked(): Boolean {
        if (!activeLayerLocked) return false
        onWarning(str(R.string.fb_layer_is_locked))
        return true
    }

    private fun saveLayerFlags() {
        val ids = layers.map { it.id }.toSet()
        val locked = lockedLayers.filter { ids.isEmpty() || it in ids }
        val hidden = timelapseHiddenLayers.filter { ids.isEmpty() || it in ids }
        val dir = feuillet.dir
        ioScope.launch { runCatching { repo.saveFeuilletLayerFlags(dir, locked, hidden) } }
    }

    // ---- Décalque (feuillet en transparence) ----

    /**
     * Rend un autre feuillet en image (côté max [maxSide]) sur un moteur sans écran, hors du thread principal.
     * Sert au décalque et à la comparaison de variantes.
     */
    fun renderSheetBitmap(sheetDir: File, maxSide: Int, scope: CoroutineScope, onResult: (Bitmap?) -> Unit) {
        scope.launch {
            val bmp = withContext(Dispatchers.IO) {
                runCatching {
                    val size = fr.pilmil.esquisse.engine.EsquisseFiles.readDocSize(sheetDir.absolutePath)
                        ?: return@runCatching null
                    val e = EsquisseEngine(HEADLESS_BUDGET, size.first, size.second, 1f, headless = true)
                    try {
                        if (!e.isCreated || e.docOpen(sheetDir.absolutePath) != EsquisseConstants.ES_OK) return@runCatching null
                        val meta = repo.readFeuilletMeta(sheetDir)
                        e.layerSetGroupHidden(meta.layerFolders.groupHiddenLayerIds())
                        val raw = ByteArray(maxSide * maxSide * 4)
                        val dims = e.renderThumbnail(maxSide, raw) ?: return@runCatching null
                        val px = IntArray(dims.first * dims.second)
                        for (i in px.indices) {
                            val o = i * 4
                            px[i] = ((raw[o + 3].toInt() and 0xFF) shl 24) or ((raw[o].toInt() and 0xFF) shl 16) or
                                ((raw[o + 1].toInt() and 0xFF) shl 8) or (raw[o + 2].toInt() and 0xFF)
                        }
                        Bitmap.createBitmap(px, dims.first, dims.second, Bitmap.Config.ARGB_8888)
                    } finally {
                        e.docClose()
                        e.destroy()
                    }
                }.getOrNull()
            }
            onResult(bmp)
        }
    }

    // ---- Variantes (branches) ----

    var variantTree by mutableStateOf<List<fr.pilmil.esquisse.library.VariantNode>>(emptyList())
        private set

    fun loadVariants(scope: CoroutineScope) {
        scope.launch { variantTree = sheetOps.variantTree(feuillet) }
    }

    fun openVariant(entry: FeuilletEntry, scope: CoroutineScope) {
        scope.launch {
            val fresh = sheetOps.findSheet(entry.carnetId, entry.meta.id) ?: return@launch
            ArrivalMessages.post(context.getString(R.string.fb_switched_branch_fmt, fresh.meta.branchName ?: fresh.meta.title))
            onOpenSheet(fresh)
        }
    }

    fun renameBranch(entry: FeuilletEntry, name: String, scope: CoroutineScope) {
        scope.launch {
            sheetOps.renameBranch(entry, name)
            variantTree = sheetOps.variantTree(feuillet)
            onSuccess(str(R.string.fb_variant_renamed), false)
        }
    }

    fun adoptVariant(entry: FeuilletEntry, scope: CoroutineScope) {
        scope.launch {
            if (sheetOps.adoptVariant(entry, str(R.string.variants_before_adopt))) {
                variantTree = sheetOps.variantTree(feuillet)
                onSuccess(str(R.string.fb_variant_adopted), false)
            } else {
                report(EsquisseConstants.ES_ERR_IO)
            }
        }
    }

    fun deleteVariant(entry: FeuilletEntry, scope: CoroutineScope) {
        if (entry.meta.id == feuillet.meta.id) return
        scope.launch {
            sheetOps.discardSheet(entry)
            variantTree = sheetOps.variantTree(feuillet)
            onSuccess(str(R.string.fb_variant_deleted), false)
        }
    }

    // ---- Remplissage ----

    fun fillAt(cx: Float, cy: Float, argb: Int, settings: FillSettings) {
        if (refuseIfLocked()) return
        view.runOnEngine(redraw = true) { e ->
            val rc = e.fill(cx, cy, argb or 0xFF000000.toInt(), settings.tolerance, settings.gapPx, settings.referenceAll)
            postMain { report(rc) }
        }
        refreshLayers()
    }

    fun fillGradient(x0: Float, y0: Float, x1: Float, y1: Float, color0: Int, color1: Int, type: Int) {
        if (refuseIfLocked()) return
        layerOp { it.fillGradient(x0, y0, x1, y1, color0, color1, type) }
    }

    fun fillPattern(patternId: Int, scale: Float, angleDeg: Float, argb: Int) {
        if (refuseIfLocked()) return
        layerOp { it.fillPattern(patternId, scale, angleDeg, argb) }
    }

    fun liquifyStroke(mode: Int, radiusPx: Float, strength: Float, xy: FloatArray, nPoints: Int) {
        if (refuseIfLocked()) return
        layerOp { it.liquifyStroke(mode, radiusPx, strength, xy, nPoints) }
    }

    fun renderText(
        fontAssetName: String,
        text: String,
        x: Float,
        y: Float,
        fontPx: Float,
        argb: Int,
        align: Int,
        angleDeg: Float,
        newLayer: Boolean,
    ) {
        val ttf = runCatching { context.assets.open("fonts/$fontAssetName").use { it.readBytes() } }.getOrNull()
        if (ttf == null) {
            postMain { report(EsquisseConstants.ES_ERR_IO) }
            return
        }
        val activeId = activeLayerId
        layerOp { e ->
            if (newLayer) {
                val list = e.layers()
                val activeIdx = list.indexOfFirst { it.id == activeId }.let { if (it < 0) list.size - 1 else it }
                val newId = e.layerAdd(LayerListModel.insertAbove(activeIdx, list.size))
                if (newId > 0) {
                    e.layerSetActive(newId)
                }
            }
            e.renderText(ttf, text, x, y, fontPx, argb, align, angleDeg)
        }
    }

    // ---- Photo ----

    fun importPhoto(uri: Uri, extractLine: Boolean) {
        busyLabel = str(R.string.busy_import)
        Thread {
            var rc = EsquisseConstants.ES_ERR_IO
            try {
                val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
                context.contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, bounds) }
                val limit = max(view.canvasWidthPx, view.canvasHeightPx) * 2
                var sample = 1
                while (max(bounds.outWidth, bounds.outHeight) / sample > limit) sample *= 2
                val opts = BitmapFactory.Options().apply {
                    inSampleSize = sample
                    inPreferredConfig = Bitmap.Config.ARGB_8888
                    inPremultiplied = false
                }
                val bmp = context.contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, opts) }
                if (bmp != null) {
                    val buf = ByteBuffer.allocateDirect(bmp.width * bmp.height * 4)
                    bmp.copyPixelsToBuffer(buf)
                    buf.rewind()
                    val w = bmp.width
                    val h = bmp.height
                    bmp.recycle()
                    val mode = if (extractLine) EsquisseConstants.IMPORT_EXTRACT_LINE else EsquisseConstants.IMPORT_NORMAL
                    rc = callOnEngine { e -> e.importImage(buf, w, h, mode) } ?: EsquisseConstants.ES_ERR_STATE
                }
            } catch (_: Throwable) {
                rc = EsquisseConstants.ES_ERR_IO
            }
            postMain {
                busyLabel = null
                report(rc)
                if (rc >= 0) {
                    view.runOnEngine(redraw = true) { }
                    refreshLayers()
                }
            }
        }.start()
    }

    // ---- Fichiers ----

    private fun exportDir(): File = File(context.cacheDir, "exports").apply {
        mkdirs()
        // Les fichiers partagés ne servent plus après un jour.
        listFiles()?.filter { System.currentTimeMillis() - it.lastModified() > 24L * 3600_000L }?.forEach { it.delete() }
    }

    private fun safeName(): String =
        feuillet.meta.title.replace(Regex("[^A-Za-z0-9_-]"), "_").take(40).ifEmpty { "esquisse" }

    fun export(format: ExportFormat, withPaper: Boolean = true) {
        val out = File(exportDir(), "${safeName()}_${System.currentTimeMillis() % 100000}.${format.ext}")
        busyLabel = str(R.string.busy_export)
        // Papier et grain du PNG selon la règle commune aux exports (même grain que l'écran et le PDF, aucun en transparent).
        val pngPaper = ExportPaper.forPng(feuillet.meta.copy(paperColorArgb = paperArgb, paperGrain = paperGrain), withPaper)
        view.runOnEngine { e ->
            val rc = when (format) {
                ExportFormat.ORA -> e.exportOra(out.absolutePath)
                ExportFormat.PSD -> e.exportPsd(out.absolutePath)
                ExportFormat.PNG -> exportPng(e, out, pngPaper)
                ExportFormat.JPG -> e.exportJpg(out.absolutePath, 92)
            }
            postMain {
                busyLabel = null
                if (rc == EsquisseConstants.ES_OK && out.isFile) {
                    if (format == ExportFormat.ORA || format == ExportFormat.PSD) share(out, format.mime) else offer(out, format.mime)
                } else {
                    out.delete()
                    report(if (rc >= 0) EsquisseConstants.ES_ERR_IO else rc)
                }
            }
        }
    }

    /** Le moteur lit le papier dans ses réglages de présentation : sans niveaux de gris ni quadrillage, puis on les rétablit. */
    private fun exportPng(e: EsquisseEngine, out: File, paper: ExportPaper.Options): Int {
        e.setPresentOptions(paper.paperArgb, paper.grain, false, 0, 0f, 0)
        return try {
            e.exportPng(out.absolutePath, paper.withPaper)
        } finally {
            applyTo(e)
        }
    }

    private fun offer(file: File, mime: String) {
        pendingExport?.file?.delete()
        pendingExport = PendingExport(file, mime)
    }

    /** Ferme la boîte et supprime le fichier du cache. */
    fun discardExport() {
        pendingExport?.file?.delete()
        pendingExport = null
    }

    /** Partage : le fichier reste en cache (le destinataire le lit après coup), le balayage de 24 h le retire. */
    fun shareExport() {
        val p = pendingExport ?: return
        pendingExport = null
        if (p.mime.startsWith("video/")) {
            context.startActivity(TimelapseEncoder.createShareIntent(context, p.file).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
        } else {
            share(p.file, p.mime)
        }
    }

    /** Copie en flux vers la médiathèque (Movies/Esquisse ou Pictures/Esquisse) hors du thread principal. */
    fun saveExport(scope: kotlinx.coroutines.CoroutineScope) {
        val p = pendingExport ?: return
        pendingExport = null
        val name = MediaStoreSaver.displayName(feuillet.meta.title, p.file.extension)
        scope.launch(Dispatchers.IO) {
            val ok = try {
                MediaStoreSaver.save(context, p.file, p.mime, name)
                true
            } catch (_: Throwable) {
                false
            }
            p.file.delete()
            withContext(Dispatchers.Main) {
                onMessage(
                    str(
                        when {
                            !ok -> R.string.msg_save_failed
                            p.mime.startsWith("video/") -> R.string.msg_video_saved
                            else -> R.string.msg_image_saved
                        },
                    ),
                )
            }
        }
    }

    private fun share(file: File, mime: String) {
        val uri = FileProvider.getUriForFile(context, "${context.packageName}.fileprovider", file)
        val send = Intent(Intent.ACTION_SEND).apply {
            type = mime
            putExtra(Intent.EXTRA_STREAM, uri)
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        }
        context.startActivity(
            Intent.createChooser(send, str(R.string.atelier_export_share)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
        )
    }

    /** Copie le fichier choisi dans le cache (le moteur lit un chemin et se fie à l'extension), puis l'importe. */
    fun importDocument(uri: Uri, scope: kotlinx.coroutines.CoroutineScope) {
        busyLabel = str(R.string.busy_import)
        scope.launch(Dispatchers.IO) {
            val name = context.contentResolver.query(uri, arrayOf(android.provider.OpenableColumns.DISPLAY_NAME), null, null, null)
                ?.use { if (it.moveToFirst()) it.getString(0) else null } ?: "import"
            val lower = name.lowercase()
            val ext = when {
                lower.endsWith(".psd") -> "psd"
                lower.endsWith(".ora") -> "ora"
                else -> ""
            }
            if (ext.isEmpty()) {
                withContext(Dispatchers.Main) { busyLabel = null; onMessage(str(R.string.msg_import_format)) }
                return@launch
            }
            val tmp = File(exportDir(), "import_${System.nanoTime()}.$ext")
            val copied = runCatching {
                context.contentResolver.openInputStream(uri)?.use { i -> tmp.outputStream().use { o -> i.copyTo(o) } } != null
            }.getOrDefault(false)
            val outcome = if (copied) sheetOps.importDocument(feuillet.carnetId, tmp, name.substringBeforeLast('.').take(40))
            else ImportOutcome(null, EsquisseConstants.ES_ERR_IO, "")
            tmp.delete()
            withContext(Dispatchers.Main) {
                busyLabel = null
                val sheet = outcome.sheet
                if (sheet == null) report(if (outcome.rc >= 0) EsquisseConstants.ES_ERR_IO else outcome.rc) else {
                    if (outcome.warnings.isNotBlank()) onMessage(outcome.warnings.lines().first())
                    onOpenSheet(sheet)
                }
            }
        }
    }

    // ---- Frise d'historique ----

    private class PreviewRequest(val step: Int, val onReady: (Bitmap?) -> Unit)

    // Une seule demande en attente par taille (les vignettes 96 px de la frise et l'aperçu courant ne
    // s'écrasent pas entre eux) : une demande remplacée avant d'être servie reçoit null.
    private val pendingPreview = ConcurrentHashMap<Int, AtomicReference<PreviewRequest?>>()
    private val previewScope = CoroutineScope(SupervisorJob() + Dispatchers.Default)

    fun requestPreview(step: Int, maxSide: Int, onReady: (Bitmap?) -> Unit) {
        val slot = pendingPreview.getOrPut(maxSide) { AtomicReference(null) }
        slot.getAndSet(PreviewRequest(step, onReady))?.let { old -> postMain { old.onReady(null) } }
        view.runOnEngine { e ->
            // Dernière valeur demandée ; null si une tâche précédente l'a déjà servie.
            val req = slot.getAndSet(null) ?: return@runOnEngine
            val raw = ByteArray(maxSide * maxSide * 4)
            val dims = e.historyPreview(req.step, maxSide, raw)
            if (dims == null) {
                postMain { req.onReady(null) }
                return@runOnEngine
            }
            // Conversion hors du thread moteur : RGBA du moteur = ordre mémoire d'ARGB_8888 ; vignette opaque.
            previewScope.launch {
                val bmp = runCatching {
                    Bitmap.createBitmap(dims.first, dims.second, Bitmap.Config.ARGB_8888).also {
                        it.copyPixelsFromBuffer(ByteBuffer.wrap(raw, 0, dims.first * dims.second * 4))
                        it.setHasAlpha(false)
                    }
                }.getOrNull()
                postMain { req.onReady(bmp) }
            }
        }
    }

    /** La frise se ferme : libère le moteur d'aperçu persistant. */
    fun endPreview() {
        pendingPreview.values.forEach { slot -> slot.getAndSet(null)?.let { old -> postMain { old.onReady(null) } } }
        view.runOnEngine { e -> e.historyPreviewEnd() }
    }

    fun loadHistoryMarkers() {
        view.runOnEngine { e ->
            val markers = e.historyMarkers()
            postMain { historyMarkers = markers }
        }
    }

    fun canSelectiveUndo(step: Int, onResult: (Boolean) -> Unit) {
        view.runOnEngine { e ->
            val ok = e.historyCanSelectiveUndo(step)
            postMain { onResult(ok) }
        }
    }

    fun findStroke(x: Float, y: Float, tolerance: Float, onResult: (Int) -> Unit) {
        if (activeLayerLocked) {
            onWarning(str(R.string.fb_layer_is_locked))
            onResult(0)
            return
        }
        view.runOnEngine { e ->
            val step = e.historyStrokeAt(x, y, tolerance)
            postMain { onResult(step) }
        }
    }

    fun removeStroke(x: Float, y: Float, tolerance: Float, expectedStep: Int, expectedLayer: Int, onDone: () -> Unit) {
        if (isLocked(expectedLayer) || expectedLayer != activeLayerId) {
            onDone()
            return
        }
        view.runOnEngine(redraw = true) { e ->
            val current = e.historyStrokeAt(x, y, tolerance)
            val rc = if (current == expectedStep) {
                e.historySelectiveUndo(current)
            } else {
                EsquisseConstants.ES_ERR_STATE
            }
            if (rc == EsquisseConstants.ES_OK) refreshLayers()
            postMain {
                if (rc == EsquisseConstants.ES_OK) {
                    onSuccess(context.getString(R.string.fb_step_removed_fmt, expectedStep), true)
                } else {
                    report(rc)
                }
                onDone()
            }
        }
    }

    fun selectiveUndo(step: Int, onDone: (Boolean) -> Unit) {
        view.runOnEngine(redraw = true) { e ->
            val rc = e.historySelectiveUndo(step)
            if (rc == EsquisseConstants.ES_OK) {
                refreshLayers()
            }
            postMain {
                if (rc != EsquisseConstants.ES_OK) report(rc) else onSuccess(context.getString(R.string.fb_step_removed_fmt, step), true)
                onDone(rc == EsquisseConstants.ES_OK)
            }
        }
    }

    fun forkHistoryLayer(step: Int, layerId: Int, onDone: (Boolean) -> Unit) {
        view.runOnEngine(redraw = true) { e ->
            val rc = e.historyForkLayer(step, layerId)
            if (rc > 0) {
                refreshLayers()
            }
            postMain {
                if (rc <= 0) report(rc) else onSuccess(context.getString(R.string.fb_layer_forked_fmt, step), true)
                onDone(rc > 0)
            }
        }
    }

    fun createVariant(step: Int, scope: kotlinx.coroutines.CoroutineScope) {
        busyLabel = str(R.string.busy_variant)
        scope.launch {
            val title = str(R.string.variant_title_fmt).format(feuillet.meta.title)
            val draft = sheetOps.prepareVariantSheet(
                feuillet, title, view.canvasWidthPx, view.canvasHeightPx,
                step = step, branchBase = str(R.string.variant_branch_base),
            )
            if (draft == null) {
                busyLabel = null
                report(EsquisseConstants.ES_ERR_IO)
                return@launch
            }
            view.runOnEngine { e ->
                val rc = e.historyFork(step, draft.dir.absolutePath)
                postMain {
                    scope.launch variantResult@{
                        var published: FeuilletEntry? = null
                        try {
                            if (rc >= 0) published = sheetOps.publishVariant(draft)
                        } catch (_: java.io.IOException) {
                            report(EsquisseConstants.ES_ERR_IO)
                            return@variantResult
                        } finally {
                            if (published == null) {
                                withContext(kotlinx.coroutines.NonCancellable) {
                                    sheetOps.discardVariantDraft(draft)
                                }
                            }
                            busyLabel = null
                        }
                        val sheet = published
                        if (sheet == null) {
                            report(if (rc < 0) rc else EsquisseConstants.ES_ERR_IO)
                            return@variantResult
                        }
                        ArrivalMessages.post(
                            context.getString(
                                R.string.fb_variant_created_fmt,
                                sheet.meta.branchName ?: sheet.meta.title,
                                step,
                            ),
                        )
                        onOpenSheet(sheet)
                    }
                }
            }
        }
    }

    // ---- PDF et timelapse (threads de travail) ----

    /** Exécute [block] sur le thread de rendu et attend le résultat (ne jamais appeler depuis le thread principal). */
    private fun <T> callOnEngine(block: (EsquisseEngine) -> T): T? {
        val result = AtomicReference<T?>(null)
        val latch = CountDownLatch(1)
        view.runOnEngine { e ->
            try {
                result.set(block(e))
            } finally {
                latch.countDown()
            }
        }
        return if (latch.await(120, TimeUnit.SECONDS)) result.get() else null
    }

    fun cancelBusy() {
        cancelFlag.set(true)
    }

    /** PDF du carnet entier, ou du feuillet ouvert seul si [onlyThisSheet] (retour d'essai : export par feuille). */
    fun exportPdf(uri: Uri, carnetTitle: String, scope: kotlinx.coroutines.CoroutineScope, onlyThisSheet: Boolean = false) {
        busyLabel = str(R.string.busy_pdf)
        cancelFlag.set(false)
        scope.launch(Dispatchers.IO) {
            var rc = EsquisseConstants.ES_OK
            try {
                val ordered = if (onlyThisSheet) listOf(feuillet) else HeadlessSheetBands.orderedSheets(repo, feuillet.carnetId)
                val sheets = ordered.map { sheet ->
                    val source: BandSource = if (sheet.meta.id == feuillet.meta.id) {
                        MainEngineBands(view.canvasWidthPx, view.canvasHeightPx)
                    } else {
                        HeadlessSheetBands(sheet)
                    }
                    PdfSheetInput(sheet.meta.title, source)
                }.filter { it.source.width > 0 }
                val title = if (onlyThisSheet) feuillet.meta.title else carnetTitle
                PdfNotebookExporter().exportToUri(context, uri, title, sheets, isCancelled = { cancelFlag.get() })
            } catch (_: java.util.concurrent.CancellationException) {
                rc = EsquisseConstants.ES_OK
            } catch (_: Throwable) {
                rc = EsquisseConstants.ES_ERR_IO
            }
            withContext(Dispatchers.Main) {
                busyLabel = null
                report(rc)
                if (rc == EsquisseConstants.ES_OK && !cancelFlag.get()) onSuccess(str(R.string.msg_pdf_done), false)
            }
        }
    }

    private inner class MainEngineBands(override val width: Int, override val height: Int) : BandSource {
        override fun readBand(scale: Float, y0: Int, h: Int, out: ByteArray) {
            val rc = callOnEngine { e -> e.exportBand(scale, y0, h, out) }
            if (rc == null || rc < 0) throw java.io.IOException("Lecture de bande impossible ($rc)")
        }
    }

    fun reportError(rc: Int) = report(rc)
    fun offerExport(file: File, mime: String) = offer(file, mime)

    fun exportTimelapse(
        scope: kotlinx.coroutines.CoroutineScope,
        startStep: Int = 0,
        endStep: Int = -1,
    ) {
        busyLabel = str(R.string.busy_timelapse)
        cancelFlag.set(false)
        exportDir() // balaie les exports de plus d'un jour avant d'en créer un nouveau
        scope.launch(Dispatchers.IO) {
            var file: File? = null
            var rc = EsquisseConstants.ES_OK
            try {
                val count = callOnEngine { it.historyCount() } ?: 0
                val effectiveEnd = if (endStep < 0) count else endStep.coerceIn(startStep, count)
                val span = effectiveEnd - startStep.coerceAtLeast(0)
                if (count <= 0 || span <= 0) {
                    rc = EsquisseConstants.ES_ERR_STATE
                } else {
                    // Vise ~10 s de vidéo (DEFAULT_FPS images par seconde).
                    val per = max(1, (span + TimelapseEncoder.DEFAULT_FPS * TIMELAPSE_TARGET_SECONDS - 1) /
                        (TimelapseEncoder.DEFAULT_FPS * TIMELAPSE_TARGET_SECONDS))
                    val src = EngineFrames(TIMELAPSE_SIDE, per, startStep.coerceAtLeast(0), effectiveEnd)
                    if (!src.open()) {
                        rc = src.openRc
                    } else {
                        try {
                            file = TimelapseEncoder().encodeToCacheMp4(
                                context, src, safeName(), totalFramesHint = span / per + 1,
                                isCancelled = { cancelFlag.get() },
                            )
                        } finally {
                            src.close()
                        }
                    }
                }
            } catch (_: java.util.concurrent.CancellationException) {
                file = null
            } catch (_: Throwable) {
                rc = EsquisseConstants.ES_ERR_IO
            }
            withContext(Dispatchers.Main) {
                busyLabel = null
                val f = file
                if (f != null) {
                    offer(f, "video/mp4")
                } else {
                    report(rc)
                }
            }
        }
    }

    /**
     * Archive le journal du feuillet seul (sans tuiles) dans [uri] (document créé par le sélecteur système).
     * Le journal est relu directement sur disque : le moteur l'écrit au fil des traits, aucun appel au moteur n'est
     * nécessaire hormis la taille de toile. En cas d'échec le document vide est supprimé.
     */
    fun archiveJournal(uri: Uri, scope: kotlinx.coroutines.CoroutineScope) {
        busyLabel = str(R.string.busy_journal_archive)
        val width = view.canvasWidthPx
        val height = view.canvasHeightPx
        scope.launch(Dispatchers.IO) {
            var failure: Throwable? = null
            try {
                val meta = LibraryRepository(context.filesDir).readFeuilletMeta(feuillet.dir)
                val out = context.contentResolver.openOutputStream(uri)
                    ?: throw JournalArchiveException(JournalArchiveException.Reason.IO, "Flux de sortie indisponible")
                out.use { JournalArchiveWriter.export(feuillet.dir, meta, width, height, it) }
            } catch (t: Throwable) {
                failure = t
                runCatching { DocumentsContract.deleteDocument(context.contentResolver, uri) }
            }
            withContext(Dispatchers.Main) {
                busyLabel = null
                val error = failure
                onMessage(str(if (error == null) R.string.msg_journal_archived else journalArchiveErrorRes(error)))
            }
        }
    }

    private inner class EngineFrames(
        private val maxSide: Int,
        private val per: Int,
        private val startStep: Int = 0,
        private val endStep: Int = -1,
    ) : TimelapseFrameSource {
        override var width: Int = 0
        override var height: Int = 0
        var openRc = EsquisseConstants.ES_OK
        private var first: ByteArray? = null
        private var opened = false

        /** Ouvre le rejeu et lit la première image pour connaître la taille. */
        fun open(): Boolean {
            val raw = ByteArray(maxSide * maxSide * 4)
            val got = callOnEngine { e ->
                e.timelapseSetHiddenLayers(timelapseHiddenLayers.toIntArray())
                val rc = if (startStep == 0 && endStep < 0) {
                    e.timelapseOpen(maxSide, per)
                } else {
                    e.timelapseOpenRange(maxSide, per, startStep, endStep)
                }
                if (rc != EsquisseConstants.ES_OK) return@callOnEngine rc
                opened = true
                val n = e.timelapseNext(raw)
                if (n == 1) {
                    width = e.lastWidth
                    height = e.lastHeight
                }
                n
            }
            openRc = if (got == null) EsquisseConstants.ES_ERR_STATE else if (got < 0) got else EsquisseConstants.ES_OK
            if (got != 1) return false.also { if (got == 0) openRc = EsquisseConstants.ES_ERR_STATE }
            first = raw.copyOf(width * height * 4)
            return true
        }

        override fun next(out: ByteArray): Boolean {
            first?.let {
                System.arraycopy(it, 0, out, 0, minOf(it.size, out.size))
                first = null
                return true
            }
            val n = callOnEngine { e -> e.timelapseNext(out) } ?: 0
            return n == 1
        }

        fun close() {
            if (opened) callOnEngine { e -> e.timelapseClose() }
        }
    }

    companion object {
        private const val THUMB_SIDE = 64
        private const val TIMELAPSE_SIDE = 720
        private const val TIMELAPSE_TARGET_SECONDS = 10
        private const val HEADLESS_BUDGET = 24L * 1024L * 1024L
    }
}
