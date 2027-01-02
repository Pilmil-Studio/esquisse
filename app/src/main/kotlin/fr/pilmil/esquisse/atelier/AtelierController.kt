package fr.pilmil.esquisse.atelier

import android.content.Context
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import android.os.Build
import android.provider.DocumentsContract
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.core.content.FileProvider
import fr.pilmil.esquisse.BuildConfig
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.backup.journalArchiveErrorRes
import fr.pilmil.esquisse.backup.CarnetArchivePaths
import fr.pilmil.esquisse.backup.JournalArchiveException
import fr.pilmil.esquisse.backup.JournalArchiveWriter
import fr.pilmil.esquisse.engine.EsquisseFiles
import fr.pilmil.esquisse.engine.LinkableLayer
import fr.pilmil.esquisse.engine.SheetLink
import fr.pilmil.esquisse.backup.journalArchiveErrorRes
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.DeviceProfile
import fr.pilmil.esquisse.engine.EngineLayer
import fr.pilmil.esquisse.engine.EngineNode
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.HistoryMarker
import fr.pilmil.esquisse.engine.ImportedPaper
import fr.pilmil.esquisse.engine.ProvenanceSummary
import fr.pilmil.esquisse.engine.RamTier
import fr.pilmil.esquisse.export.BandSource
import fr.pilmil.esquisse.export.ExportPaper
import fr.pilmil.esquisse.export.HeadlessSheetBands
import fr.pilmil.esquisse.export.MediaStoreSaver
import fr.pilmil.esquisse.export.PdfNotebookExporter
import fr.pilmil.esquisse.export.PdfSheetInput
import fr.pilmil.esquisse.input.ColorDropEngine
import fr.pilmil.esquisse.input.ColorDropSession
import fr.pilmil.esquisse.input.LatestOnly
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.ui.StrokeRemovalTarget
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.LayerFolder
import fr.pilmil.esquisse.library.PaperTexture
import fr.pilmil.esquisse.library.SimpleJson
import fr.pilmil.esquisse.library.groupHiddenLayerIds
import fr.pilmil.esquisse.prefs.UserPrefsData
import fr.pilmil.esquisse.provenance.AndroidKeystoreSigner
import fr.pilmil.esquisse.provenance.AtelierMasterKey
import fr.pilmil.esquisse.provenance.DefaultProvenanceNativeAdapter
import fr.pilmil.esquisse.provenance.EcDsaEncoding
import fr.pilmil.esquisse.provenance.ImportedReceiptResult
import fr.pilmil.esquisse.provenance.ProofArchiveBuilder
import fr.pilmil.esquisse.provenance.ProofBundleExportInput
import fr.pilmil.esquisse.provenance.ProofExporter
import fr.pilmil.esquisse.provenance.ProvenanceEnvelope
import fr.pilmil.esquisse.timelapse.TimelapseEncoder
import fr.pilmil.esquisse.timelapse.TimelapseFrameSource
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.filterNotNull
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import fr.pilmil.esquisse.ui.VariantPreviewLoader
import fr.pilmil.esquisse.ui.VariantSideBySideModel
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.security.SecureRandom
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
    /** Le remplissage se glisse sous le bord du trait. */
    val underLine: Boolean = false,
) {
    val underPx: Int get() = if (underLine) 2 else 0
}

enum class ExportFormat(val ext: String, val mime: String) {
    ORA("ora", "image/openraster"),
    PSD("psd", "image/vnd.adobe.photoshop"),
    PNG("png", "image/png"),
    JPG("jpg", "image/jpeg"),
    SVG("svg", "image/svg+xml"),
}

/** Export prêt dans le cache, en attente du choix Enregistrer / Partager. */
class PendingExport(val file: File, val mime: String)

/** Limite de l'appareil visée par une action : choisit le message affiché sur ES_ERR_LIMIT. */
private enum class DeviceLimit { LAYERS, GROUP_DEPTH }

/** Titre du feuillet source d'un calque lié ; [readable] faux : la source ne se lit plus. */
data class LayerSheetLink(val sheetTitle: String, val readable: Boolean)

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
    /** Calques seuls, du bas vers le haut. */
    var layers by mutableStateOf<List<EngineLayer>>(emptyList())
        private set

    /** Arbre complet (calques et groupes) en ordre plat, du bas vers le haut. */
    var nodes by mutableStateOf<List<EngineNode>>(emptyList())
        private set

    var comicBoard by mutableStateOf(ComicBoardConfig())
    val physicalPaper: fr.pilmil.esquisse.engine.PaperFormat? get() = feuillet.meta.physicalPaper

    /** Limites de l'appareil transmises au moteur. */
    var maxGroupDepth by mutableStateOf(RamTier.RAM_2G.maxGroupDepth)
        private set
    var maxLayers by mutableStateOf(RamTier.RAM_2G.maxLayers)
        private set

    var activeLayerId by mutableStateOf(-1)
        private set

    /** Calques liés à un autre feuillet du carnet, par identifiant de calque. */
    var sheetLinks by mutableStateOf<Map<Int, LayerSheetLink>>(emptyMap())
        private set

    var referenceLayerId by mutableStateOf(-1)
        private set
    val thumbs = mutableStateMapOf<Int, Bitmap>()

    /** Miniatures des masques (calques et groupes), en niveaux de gris : blanc = révélé. */
    val maskThumbs = mutableStateMapOf<Int, Bitmap>()

    /** État de l'édition interactive des courbes Bézier sur un calque vectoriel. */
    var vectorEdit by mutableStateOf(VectorEditState())
        private set

    /** Nœud dont le masque reçoit les traits (cible Masque du moteur) ; 0 = cible Pixels. */
    var maskEditNodeId by mutableStateOf(0)
        private set

    /** Porteur de la cible Masque, sur le thread du moteur. */
    private var maskCarrier = 0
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
    var provenanceSummary by mutableStateOf<ProvenanceSummary?>(null)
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

    /** Réglages, calques de réglage et texte, tampon de clonage, aperçu motif, opérations sur la toile. */
    val studio = StudioOps(this, view, context, feuillet)
    val aids = StudioAids(this, view, context, feuillet)

    private val cancelFlag = AtomicBoolean(false)
    private val refreshQueued = AtomicBoolean(false)
    private var paperArgb = feuillet.meta.paperColorArgb
    private var stringPullDp = 0f
    private var quickShape = true
    private var stabilizationPct = 25f
    private var shadingOn = false
    private var shadingAngleDeg = UserPrefsData.DEFAULT_SHADING_ANGLE_DEG

    private fun str(id: Int) = context.getString(id)

    /** Calques liés ou transformés : le moteur y refuse toute écriture de pixels. */
    var projectedLayers by mutableStateOf<Set<Int>>(emptySet())
        private set

    val activeLayerProjected: Boolean get() = activeLayerId in projectedLayers

    /** Message d'un refus du moteur sur l'un des calques [ids], 0 sinon (voir `layerOp`). */
    private fun projectedFailure(vararg ids: Int): (Int) -> Int = { rc ->
        if (rc == EsquisseConstants.ES_ERR_UNSUPPORTED && ids.any { it in projectedLayers }) R.string.msg_layer_projected else 0
    }

    private fun report(rc: Int, limit: DeviceLimit = DeviceLimit.LAYERS) {
        when {
            rc >= 0 -> Unit
            rc == EsquisseConstants.ES_ERR_LIMIT -> onWarning(
                when (limit) {
                    DeviceLimit.LAYERS -> context.getString(R.string.ux_groupes_limit_layers, maxLayers)
                    DeviceLimit.GROUP_DEPTH -> context.getString(R.string.ux_groupes_limit_depth, maxGroupDepth)
                },
            )
            rc == EsquisseConstants.ES_ERR_UNSUPPORTED -> onMessage(
                str(if (activeLayerProjected) R.string.msg_layer_projected else unsupportedMessage()),
            )
            else -> onMessage(str(R.string.msg_action_failed))
        }
    }

    @androidx.annotation.StringRes
    internal fun unsupportedMessage(): Int = unsupportedMessage(
        vectorActive = layers.any { it.id == activeLayerId && it.isVector },
        maskTarget = maskEditNodeId != 0,
    )

    private fun postMain(block: () -> Unit) {
        view.post(block)
    }

    // ---- Réglages du moteur ----

    /**
     * Transmet au moteur les limites du palier de l'appareil ; sans cet appel, il garde celles du palier 2 Go.
     * Rappelé avant chaque création, et par [followDeviceClass] quand la classe n'est connue qu'après l'ouverture.
     */
    private fun applyLimits(e: EsquisseEngine) {
        val capacity = DeviceProfile.sessionCapacity(context)
        e.setLimits(capacity.maxGroupDepth, capacity.maxLayers)
        postMain {
            maxGroupDepth = capacity.maxGroupDepth
            maxLayers = capacity.maxLayers
        }
    }

    /** Premier lancement : les plafonds du palier réel remplacent les valeurs prudentes dès la fin du classement. */
    private fun followDeviceClass() {
        if (DeviceProfile.resolvedClass() != null) return
        ioScope.launch {
            DeviceProfile.resolvedClassFlow.filterNotNull().first()
            view.runOnEngine { applyLimits(it) }
        }
    }

    private fun applyTo(e: EsquisseEngine) {
        val (cx, cy) = display.resolvedCenter(e.canvasWidth, e.canvasHeight)
        e.setSymmetry(display.symmetryMode, cx, cy, display.radialCount)
        e.setSymmetryOrganic(display.organic)
        e.setPresentOptions(
            paperArgb, paperGrain, display.grayscale, display.gridType, display.gridSpacing,
            DisplayOptions.GRID_COLOR_ARGB, display.negative,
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
        view.applyGridSnap(initial.toGridSnap())
        val setup: (EsquisseEngine) -> Unit = { e ->
            applyLimits(e)
            applyTo(e)
            e.layerSetGroupHidden(hiddenFolderLayerIds)
        }
        view.engineSetup = setup
        view.runOnEngine(redraw = true, block = setup)
        followDeviceClass()
        refreshLayers()
        refreshProvenanceSummary()
    }

    fun refreshProvenanceSummary() {
        view.readProvenanceSummary { summary ->
            provenanceSummary = summary
        }
    }

    fun applyDisplay(options: DisplayOptions) {
        display = options
        view.mirror = options.mirror
        view.applyGridSnap(options.toGridSnap())
        view.runOnEngine(redraw = true) { applyTo(it) }
    }

    /** Active ou coupe l'aimantation ; renvoie les options à garder par l'écran, qui les possède. */
    fun setGridSnap(enabled: Boolean): DisplayOptions {
        val next = display.copy(gridSnap = enabled)
        display = next
        view.applyGridSnap(next.toGridSnap())
        return next
    }

    /** Papier du fichier ORA d'où vient ce feuillet, ou null (déjà repris dans sa fiche à l'importation). */
    fun readImportedPaper(onResult: (ImportedPaper?) -> Unit) {
        view.runOnEngine { e ->
            val paper = e.docImportedPaper()
            postMain { onResult(paper) }
        }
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
            applyPendingTemplateLayersIfNeeded(e)
            val tree = e.nodes()
            val list = tree.filterNot { it.isGroup }.map { it.toLayer() }
            val count = e.historyCount()
            val links = list.mapNotNull { l -> e.sheetLink(l.id)?.let { l.id to describeSheetLink(it) } }.toMap()
            val matrix = FloatArray(6)
            val projected = list.map { it.id }.filter { id ->
                id in links || e.linkedRasterSource(id) > 0 ||
                    (e.getRasterAffine(id, matrix) == EsquisseConstants.ES_OK && !matrix.contentEquals(IDENTITY_MATRIX))
            }.toSet()
            val bufs = HashMap<Int, Bitmap>()
            // La cible revient aux pixels d'elle-même (calque actif changé, masque retiré, annulation) : on relit.
            val editing = MaskModel.editingNode(tree, e.editTargetGet(), maskCarrier)
            val maskBufs = HashMap<Int, Bitmap>()
            if (withThumbs) {
                val gray = ByteArray(THUMB_SIDE * THUMB_SIDE)
                for (n in tree) {
                    if (!n.hasMask) continue
                    val dims = e.maskThumbnail(n.id, THUMB_SIDE, gray) ?: continue
                    val px = MaskModel.thumbnailArgb(gray, dims.first, dims.second)
                    if (px.size != dims.first * dims.second || px.isEmpty()) continue
                    maskBufs[n.id] = Bitmap.createBitmap(px, dims.first, dims.second, Bitmap.Config.ARGB_8888)
                }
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
                nodes = tree
                layers = list
                sheetLinks = links
                projectedLayers = projected
                historyCount = max(count, 0)
                if (activeLayerId !in list.map { it.id }) activeLayerId = list.lastOrNull()?.id ?: -1
                thumbs.keys.retainAll(list.map { it.id }.toSet())
                bufs.forEach { (id, bmp) -> thumbs[id] = bmp }
                maskThumbs.keys.retainAll(tree.filter { it.hasMask }.map { it.id }.toSet())
                maskBufs.forEach { (id, bmp) -> maskThumbs[id] = bmp }
                maskEditNodeId = editing
            }
        }
    }

    private fun layerOp(
        redraw: Boolean = true,
        @androidx.annotation.StringRes success: Int = 0,
        undoable: Boolean = true,
        limit: DeviceLimit = DeviceLimit.LAYERS,
        failure: (Int) -> Int = { 0 },
        op: (EsquisseEngine) -> Int,
    ) {
        view.runOnEngine(redraw) { e ->
            val rc = op(e)
            if (rc < 0) {
                val message = failure(rc)
                postMain { if (message != 0) onWarning(str(message)) else report(rc, limit) }
            } else if (success != 0) {
                postMain { onSuccess(str(success), undoable) }
            }
        }
        refreshQueued.set(false)
        refreshLayers()
    }

    /** Opération moteur des réglages, du texte et de la toile (voir [StudioOps]) : même circuit que les calques. */
    internal fun engineOp(
        redraw: Boolean = true,
        @androidx.annotation.StringRes success: Int = 0,
        op: (EsquisseEngine) -> Int,
    ) = layerOp(redraw = redraw, success = success, op = op)

    /** Publie un arbre et la liste des calques qui en découle (mise à jour optimiste). */
    private fun publishNodes(tree: List<EngineNode>) {
        nodes = tree
        layers = tree.filterNot { it.isGroup }.map { it.toLayer() }
    }

    private fun patchNode(id: Int, change: (EngineNode) -> EngineNode) {
        publishNodes(nodes.map { if (it.id == id) change(it) else it })
    }

    /** Ajoute un calque juste au-dessus de [activeId], dans son groupe, et le rend actif (thread du moteur). */
    private fun addLayerAbove(e: EsquisseEngine, activeId: Int): Int {
        applyLimits(e)
        val insertion = LayerListModel.insertionAbove(e.nodes(), activeId)
        val id = e.layerAdd(insertion.rootIndex)
        if (id <= 0) return id
        if (insertion.spot.parentId != 0) e.layerReparent(id, insertion.spot.parentId, insertion.spot.index)
        e.layerSetActive(id)
        return id
    }

    private fun expandAncestors(id: Int) {
        LayerListModel.ancestors(nodes, id).filterNot { it.expanded }.forEach { setGroupExpanded(it.id, true) }
    }

    fun addLayer(folderId: String? = null) {
        val activeId = activeLayerId
        if (refuseInLockedGroup(activeId)) return
        // Dans un groupe, le moteur enregistre deux étapes (ajout, rangement) : « Annuler » ne suffirait pas.
        val inGroup = nodes.any { it.id == activeId && it.parentId != 0 }
        expandAncestors(activeId)
        layerOp(success = R.string.fb_layer_added, undoable = !inGroup) { e ->
            val rc = addLayerAbove(e, activeId)
            if (rc > 0) {
                postMain {
                    activeLayerId = rc
                    if (folderId != null) moveLayerToFolder(rc, folderId)
                }
            }
            rc
        }
    }

    /** Ajoute un calque vectoriel (`ES_NODE_VECTOR`) juste au-dessus du calque actif, en une seule étape annulable. */
    fun addVectorLayer(folderId: String? = null) {
        val activeId = activeLayerId
        if (refuseInLockedGroup(activeId)) return
        expandAncestors(activeId)
        layerOp(success = R.string.ux_vector_fb_added, undoable = true) { e ->
            applyLimits(e)
            val spot = LayerListModel.insertionAbove(e.nodes(), activeId).spot
            val id = e.vectorLayerAdd(spot.parentId, spot.index)
            if (id > 0) {
                e.layerSetActive(id)
                postMain {
                    activeLayerId = id
                    if (folderId != null) moveLayerToFolder(id, folderId)
                }
            }
            id
        }
    }

    /** Convertit un calque vectoriel en calque pixel standard (annulable). */
    fun rasterizeVectorLayer(id: Int) {
        if (refuseLocked(id)) return
        if (vectorEdit.layerId == id) exitVectorEdit()
        layerOp(success = R.string.ux_vector_fb_rasterized, undoable = true) { e ->
            e.vectorLayerRasterize(id)
        }
    }

    /** Active le mode d'édition des courbes Bézier sur un calque vectoriel. */
    fun enterVectorEdit(layerId: Int = activeLayerId) {
        val node = nodes.firstOrNull { it.id == layerId } ?: return
        if (!node.isVector) return
        activeLayerId = layerId
        vectorEdit = VectorEditState(active = true, layerId = layerId)
        view.runOnEngine { e -> e.layerSetActive(layerId) }
    }

    fun exitVectorEdit() {
        vectorEdit = VectorEditState()
    }

    /** Sélectionne le chemin vectoriel touché en coordonnées de toile (ou désélectionne si aucun). */
    fun selectVectorPathAt(cx: Float, cy: Float, tolerancePx: Float) {
        val lid = vectorEdit.layerId
        if (!vectorEdit.active || lid <= 0) return
        view.runOnEngine { e ->
            val hit = e.vectorPathHit(lid, cx, cy, tolerancePx)
            val path = if (hit >= 0) e.vectorPathGet(lid, hit) else null
            postMain {
                if (vectorEdit.active && vectorEdit.layerId == lid) {
                    vectorEdit = if (hit >= 0 && path != null) {
                        VectorEditState.selectPath(lid, hit, path)
                    } else {
                        VectorEditState(active = true, layerId = lid)
                    }
                }
            }
        }
    }

    /** Enregistre une modification du chemin sélectionné en une seule étape d'historique. */
    fun commitVectorPathUpdate(updated: fr.pilmil.esquisse.engine.VectorPathData) {
        val st = vectorEdit
        if (!st.active || st.layerId <= 0 || st.pathIndex < 0 || refuseLocked(st.layerId)) return
        val lid = st.layerId
        val pIdx = st.pathIndex
        view.runOnEngine(redraw = true) { e ->
            val rc = e.vectorPathUpdate(lid, pIdx, updated)
            if (rc == EsquisseConstants.ES_OK) {
                val fresh = e.vectorPathGet(lid, pIdx) ?: updated
                postMain {
                    if (vectorEdit.active && vectorEdit.layerId == lid && vectorEdit.pathIndex == pIdx) {
                        vectorEdit = VectorEditState.selectPath(lid, pIdx, fresh)
                    }
                    onSuccess(str(R.string.ux_vector_fb_path_updated), true)
                }
                refreshLayers()
            } else {
                postMain { report(rc) }
            }
        }
    }

    /** Gomme d'intersection au point touché ; la sélection est abandonnée, les indices de chemins changent. */
    fun eraseVectorIntersection(cx: Float, cy: Float, tolerancePx: Float, onErased: () -> Unit) {
        val lid = vectorEdit.layerId
        if (!vectorEdit.active || lid <= 0) return
        view.runOnEngine(redraw = true) { e ->
            val rc = e.vectorEraseIntersection(lid, cx, cy, tolerancePx)
            postMain {
                if (rc > 0) {
                    if (vectorEdit.active && vectorEdit.layerId == lid) {
                        vectorEdit = VectorEditState(active = true, layerId = lid)
                    }
                    onErased()
                    onSuccess(str(R.string.aids_vector_erased), true)
                } else if (rc == EsquisseConstants.ES_ERR_LIMIT) {
                    onWarning(str(R.string.aids_vector_too_dense))
                } else if (rc < 0) {
                    report(rc)
                }
            }
            if (rc > 0) refreshLayers()
        }
    }

    fun removeSelectedVectorPath() {
        val st = vectorEdit
        if (!st.active || st.layerId <= 0 || st.pathIndex < 0 || refuseLocked(st.layerId)) return
        val lid = st.layerId
        val pIdx = st.pathIndex
        view.runOnEngine(redraw = true) { e ->
            val rc = e.vectorPathRemove(lid, pIdx)
            if (rc == EsquisseConstants.ES_OK) {
                postMain {
                    if (vectorEdit.active && vectorEdit.layerId == lid) {
                        vectorEdit = VectorEditState(active = true, layerId = lid)
                    }
                    onSuccess(str(R.string.ux_vector_fb_path_removed), true)
                }
                refreshLayers()
            } else {
                postMain { report(rc) }
            }
        }
    }

    // ---- Calques liés à un autre feuillet ----

    private fun describeSheetLink(link: SheetLink): LayerSheetLink {
        val dir = File(feuillet.dir.parentFile, link.sheetId)
        return LayerSheetLink(if (dir.isDirectory) repo.readFeuilletMeta(dir).title else "", link.readable)
    }

    suspend fun linkableSheets(): List<FeuilletEntry> =
        sheetOps.listSheets(feuillet.carnetId).filter { it.meta.id != feuillet.meta.id }

    suspend fun linkableLayers(sheet: FeuilletEntry): List<LinkableLayer> =
        withContext(Dispatchers.IO) { EsquisseFiles.linkableLayers(sheet.dir.absolutePath) }

    fun addSheetLink(sheet: FeuilletEntry, layerId: Int) {
        val activeId = activeLayerId
        layerOp(success = R.string.sheet_link_added, undoable = false) { e ->
            applyLimits(e)
            val index = LayerListModel.insertionAbove(e.nodes(), activeId).rootIndex
            val id = e.addSheetLink(sheet.dir.name, layerId, index)
            // Le point de reprise inscrit la dépendance, lue avant toute suppression de feuillet.
            if (id > 0) e.docCheckpoint() else id
        }
    }

    fun detachSheetLink(id: Int) {
        layerOp(success = R.string.sheet_link_detached, undoable = false) { e ->
            val rc = e.detachLinkedRaster(id)
            if (rc == EsquisseConstants.ES_OK) e.docCheckpoint() else rc
        }
    }

    private val variantPreviewLoader = VariantPreviewLoader<Bitmap>()

    /**
     * Rend l'aperçu d'une variante sans jamais ouvrir un second moteur sur le feuillet courant :
     * - feuillet ouvert : export depuis le moteur actif (`callOnEngine` + `exportBand`) ;
     * - autre feuillet : `HeadlessSheetBands` sérialisé sous `Mutex`.
     */
    suspend fun renderVariantPreview(
        entry: FeuilletEntry,
        maxSide: Int = VariantSideBySideModel.MAX_PREVIEW_SIDE,
    ): Bitmap? = variantPreviewLoader.load(
        entryId = entry.meta.id,
        currentId = feuillet.meta.id,
        renderCurrent = {
            withContext(Dispatchers.Default) {
                val (outW, outH) = VariantSideBySideModel.previewSize(
                    view.canvasWidthPx,
                    view.canvasHeightPx,
                    maxSide,
                )
                if (outW <= 0 || outH <= 0) return@withContext null
                val scale = outW.toFloat() / view.canvasWidthPx.toFloat()
                val raw = ByteArray(outW * outH * 4)
                val rc = callOnEngine { e -> e.exportBand(scale, 0, outH, raw) }
                if (rc == null || rc < 0) return@withContext null
                bitmapFromRawRgba(raw, outW, outH)
            }
        },
        renderClosed = {
            withContext(Dispatchers.IO) {
                val bands = HeadlessSheetBands(entry)
                try {
                    val (outW, outH) = VariantSideBySideModel.previewSize(bands.width, bands.height, maxSide)
                    if (outW <= 0 || outH <= 0) return@withContext null
                    val scale = outW.toFloat() / bands.width.toFloat()
                    val raw = ByteArray(outW * outH * 4)
                    bands.readBand(scale, 0, outH, raw)
                    bitmapFromRawRgba(raw, outW, outH)
                } catch (_: Exception) {
                    null
                } catch (_: OutOfMemoryError) {
                    null
                } finally {
                    bands.close()
                }
            }
        },
    )

    private fun bitmapFromRawRgba(raw: ByteArray, width: Int, height: Int): Bitmap? = try {
        Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888).apply {
            copyPixelsFromBuffer(ByteBuffer.wrap(raw))
        }
    } catch (_: OutOfMemoryError) {
        null
    }

    /**
     * Transfère une copie autonome d'un calque depuis une autre variante vers le feuillet ouvert,
     * sans checkpoint forcé afin que l'opération reste immédiatement annulable et rétablissable.
     */
    fun transferLayerFromVariant(
        sourceSheet: FeuilletEntry,
        layer: LinkableLayer,
        branchName: String,
        onDone: (Boolean) -> Unit = {},
    ) {
        if (!VariantLayerTransfer.isValidSourceLayer(layer) || sourceSheet.meta.id == feuillet.meta.id) {
            onDone(false)
            return
        }
        val activeId = activeLayerId
        val targetName = VariantLayerTransfer.formatTransferredLayerName(
            layer = layer,
            sourceLabel = branchName,
            defaultLayerName = context.getString(R.string.layer_default_name, layer.rank),
        )
        view.runOnEngine(redraw = true) { e ->
            applyLimits(e)
            val index = LayerListModel.insertionAbove(e.nodes(), activeId).rootIndex
            val newId = e.addSheetLink(sourceSheet.dir.name, layer.id, index)
            if (newId <= 0) {
                postMain {
                    report(newId)
                    onDone(false)
                }
                return@runOnEngine
            }
            val detachRc = e.detachLinkedRaster(newId)
            if (detachRc != EsquisseConstants.ES_OK) {
                e.undo()
                postMain {
                    onMessage(str(R.string.variants_transfer_failed))
                    onDone(false)
                }
                return@runOnEngine
            }
            e.layerSetName(newId, targetName)
            e.layerSetActive(newId)
            postMain {
                activeLayerId = newId
                view.notifyHistoryExtended()
                refreshLayers()
                onSuccess(str(R.string.variants_transfer_done), true)
                onDone(true)
            }
        }
    }

    /** Audit structurel pré-export PSD/ORA exécuté sur le thread du moteur sans rien écrire. */
    fun prepareExchangeExportAudit(
        format: ExportFormat,
        onReady: (fr.pilmil.esquisse.export.ExchangeExportAuditReport) -> Unit,
    ) {
        if (format != ExportFormat.PSD && format != ExportFormat.ORA) {
            onReady(fr.pilmil.esquisse.export.ExchangeExportAuditReport(format, emptyList()))
            return
        }
        view.runOnEngine { e ->
            val tree = e.nodes()
            val adjustIds = mutableSetOf<Int>()
            val textIds = mutableSetOf<Int>()
            val linkedIds = mutableSetOf<Int>()
            for (node in tree) {
                if (node.isGroup) continue
                if (e.adjustLayerGet(node.id) != null) adjustIds.add(node.id)
                else if (e.textLayerGet(node.id) != null) textIds.add(node.id)
                if (e.sheetLink(node.id) != null) linkedIds.add(node.id)
            }
            val report = fr.pilmil.esquisse.export.ExchangeExportAudit.evaluate(
                format = format,
                nodes = tree,
                adjustLayerIds = adjustIds,
                textLayerIds = textIds,
                linkedLayerIds = linkedIds,
            )
            postMain { onReady(report) }
        }
    }

    fun removeLayer(id: Int) {
        if (layers.size <= 1 || layers.none { it.id == id } || refuseStructure(id)) return
        val activeId = activeLayerId
        layerOp(success = R.string.fb_layer_deleted) { e ->
            val tree = e.nodes()
            val rc = e.layerRemove(id)
            if (rc >= 0) {
                if (tree.any { it.isGroup }) {
                    // Avec des groupes, le voisin n'est pas devinable : le calque actif est fixé explicitement.
                    val next = LayerListModel.activeAfterSubtreeRemove(tree, activeId, id)
                    if (next != activeId) {
                        e.layerSetActive(next)
                        postMain { activeLayerId = next }
                    }
                } else {
                    val layerIds = tree.map { it.id }
                    postMain { activeLayerId = LayerListModel.activeAfterRemove(layerIds, activeLayerId, id) }
                }
            }
            rc
        }
    }

    fun selectLayer(id: Int) {
        activeLayerId = id
        showPixels(id)
    }

    internal val namedSelectionDirectory get() = File(feuillet.dir, "named-selections")

    var visibilityCompositionNames by mutableStateOf<List<String>>(emptyList())
        private set

    fun loadVisibilityCompositions() {
        view.runOnEngine {
            postVisibilityCompositions(runCatching { VisibilityCompositions.read(feuillet.dir) })
        }
    }

    fun saveVisibilityComposition(name: String) {
        if (name.isBlank()) return
        view.runOnEngine { engine ->
            postVisibilityCompositions(runCatching {
                val compositions = VisibilityCompositions.read(feuillet.dir)
                compositions[name.trim()] = engine.nodes().associate { it.id to it.visible }
                VisibilityCompositions.write(feuillet.dir, compositions)
                compositions
            })
        }
    }

    private fun postVisibilityCompositions(result: Result<Map<String, Map<Int, Boolean>>>) {
        postMain {
            result.onSuccess { visibilityCompositionNames = it.keys.toList() }
                .onFailure { report(EsquisseConstants.ES_ERR_IO) }
        }
    }

    fun applyVisibilityComposition(name: String) = layerOp { engine ->
        runCatching {
            val composition = VisibilityCompositions.read(feuillet.dir)[name]
            if (composition == null) EsquisseConstants.ES_ERR_ARGUMENT else engine.layerSetVisibility(composition)
        }.getOrDefault(EsquisseConstants.ES_ERR_IO)
    }

    /** Surface de dessin, pour le repère de la source du clonage. */
    internal val cloneView get() = view

    val canvasWidthPx: Int get() = view.canvasWidthPx
    val canvasHeightPx: Int get() = view.canvasHeightPx

    fun readRasterTransform(id: Int, onRead: (FloatArray) -> Unit) {
        view.runOnEngine { engine ->
            val matrix = FloatArray(6)
            val rc = engine.getRasterAffine(id, matrix)
            postMain {
                if (rc == EsquisseConstants.ES_OK) onRead(matrix) else report(rc)
            }
        }
    }

    fun setRasterTransform(id: Int, matrix: FloatArray) {
        if (!refuseLocked(id)) layerOp { it.setRasterAffine(id, matrix) }
    }

    fun setLayerRelief(id: Int, enabled: Boolean) {
        patchNode(id) { it.copy(relief = enabled) }
        layerOp(failure = { if (it == EsquisseConstants.ES_ERR_MEMORY) R.string.layer_relief_budget else 0 }) { e ->
            e.setLayerRelief(id, enabled)
        }
    }

    fun updateLayer(layer: EngineLayer) {
        val current = LayerListModel.find(nodes, layer.id)
        val restyled = current != null &&
            (current.opacity != layer.opacity || current.blendMode != layer.blendMode ||
                current.alphaLock != layer.alphaLock || current.clip != layer.clip)
        if (restyled && refuseInLockedGroup(layer.id)) return
        patchNode(layer.id) {
            it.copy(
                name = layer.name,
                opacity = layer.opacity,
                blendMode = layer.blendMode,
                visible = layer.visible,
                alphaLock = layer.alphaLock,
                clip = layer.clip,
            )
        }
        layerOp { e ->
            e.layerSetProps(layer.id, layer.opacity, layer.blendMode, layer.visible, layer.alphaLock, layer.clip)
        }
    }

    /**
     * Fixe l'opacité d'un calque ou d'un groupe (sans étape d'annulation). Termine l'aperçu de
     * [previewLayerOpacity] ; une valeur inchangée le retire sans rien écrire.
     */
    fun setLayerOpacity(id: Int, opacity: Float) {
        if (refuseInLockedGroup(id)) {
            cancelLayerOpacityPreview()
            return
        }
        pendingOpacity.set(null)
        layerOp { e ->
            val node = e.nodes().firstOrNull { it.id == id }
            val rc = when {
                node == null -> EsquisseConstants.ES_ERR_ARGUMENT
                node.opacity == opacity -> EsquisseConstants.ES_OK
                else -> e.layerSetProps(id, opacity, node.blendMode, node.visible, node.alphaLock, node.clip)
            }
            if (rc < 0 || node?.opacity == opacity) e.layerClearOpacityPreview()
            rc
        }
    }

    private class OpacityRequest(val id: Int, val opacity: Float)

    private val pendingOpacity = AtomicReference<OpacityRequest?>(null)

    /**
     * Montre une opacité pendant que le doigt glisse, sans rien écrire dans l'historique : seule la dernière valeur
     * demandée est rendue. Le geste se termine par [setLayerOpacity] ou par [cancelLayerOpacityPreview].
     */
    fun previewLayerOpacity(id: Int, opacity: Float) {
        if (GroupLocks.inLockedGroup(nodes, lockedLayers, id)) return
        pendingOpacity.set(OpacityRequest(id, opacity.coerceIn(0f, 1f)))
        view.runOnEngine(redraw = true) { e ->
            pendingOpacity.getAndSet(null)?.let { e.layerSetOpacityPreview(it.id, it.opacity) }
        }
    }

    /** Geste abandonné ou panneau fermé : le calque reprend son opacité enregistrée. */
    fun cancelLayerOpacityPreview() {
        pendingOpacity.set(null)
        view.runOnEngine(redraw = true) { it.layerClearOpacityPreview() }
    }

    fun renameLayer(id: Int, name: String) {
        val clean = name.trim().take(60)
        if (clean.isEmpty()) return
        patchNode(id) { it.copy(name = clean) }
        layerOp(redraw = false) { it.layerSetName(id, clean) }
    }

    /** Déplace un calque ou un groupe (avec son contenu), parmi ses frères ou vers un autre parent. */
    fun moveNode(id: Int, spot: NodeSpot) {
        val node = LayerListModel.find(nodes, id) ?: return
        if (LayerListModel.isCurrentSpot(nodes, id, spot)) return
        // Ni sortir d'un groupe verrouillé, ni y entrer.
        if (refuseStructure(id) || (spot.parentId != 0 && refuseInLockedGroup(spot.parentId))) return
        if (!LayerListModel.canReparent(nodes, id, spot.parentId, maxGroupDepth)) {
            report(EsquisseConstants.ES_ERR_LIMIT, DeviceLimit.GROUP_DEPTH)
            return
        }
        val sameParent = node.parentId == spot.parentId
        if (!sameParent && LayerListModel.find(nodes, spot.parentId)?.expanded == false) {
            setGroupExpanded(spot.parentId, true)
        }
        publishNodes(LayerListModel.applyMove(nodes, id, spot))
        layerOp(limit = DeviceLimit.GROUP_DEPTH) { e ->
            if (sameParent) {
                e.layerMove(id, spot.index)
            } else {
                applyLimits(e)
                e.layerReparent(id, spot.parentId, spot.index)
            }
        }
    }

    // ---- Groupes (évolution 19) ----

    private fun newGroupName(): String =
        LayerListModel.nextGroupName(nodes) { context.getString(R.string.ux_groupes_default_name, it) }

    /** Groupe vide juste au-dessus du calque actif. */
    fun addGroup() {
        val activeId = activeLayerId
        if (refuseInLockedGroup(activeId)) return
        val name = newGroupName()
        expandAncestors(activeId)
        layerOp(success = R.string.ux_groupes_fb_created, limit = DeviceLimit.GROUP_DEPTH) { e ->
            applyLimits(e)
            val spot = LayerListModel.insertionAbove(e.nodes(), activeId).spot
            val id = e.groupAdd(spot.parentId, spot.index)
            if (id > 0) e.layerSetName(id, name)
            id
        }
    }

    /** Range un calque ou un groupe dans un nouveau groupe, à sa place. */
    fun wrapInGroup(id: Int) {
        if (refuseStructure(id)) return
        val name = newGroupName()
        layerOp(success = R.string.ux_groupes_fb_created, limit = DeviceLimit.GROUP_DEPTH) { e ->
            applyLimits(e)
            val groupId = e.groupWrap(intArrayOf(id))
            if (groupId > 0) e.layerSetName(groupId, name)
            groupId
        }
    }

    fun ungroup(id: Int) {
        if (refuseStructure(id)) return
        layerOp(success = R.string.ux_groupes_fb_ungrouped) { it.groupUngroup(id) }
    }

    fun removeGroup(id: Int) {
        if (refuseStructure(id)) return
        if (!LayerListModel.canRemoveSubtree(nodes, id)) {
            onWarning(str(R.string.ux_groupes_keep_one_layer))
            return
        }
        val activeId = activeLayerId
        layerOp(success = R.string.ux_groupes_fb_deleted) { e ->
            val next = LayerListModel.activeAfterSubtreeRemove(e.nodes(), activeId, id)
            val rc = e.groupRemove(id)
            if (rc >= 0 && next != activeId) {
                e.layerSetActive(next)
                postMain { activeLayerId = next }
            }
            rc
        }
    }

    /** Remplace le groupe par un calque ; s'il contenait le calque actif, le nouveau calque le devient. */
    fun flattenGroup(id: Int) {
        if (refuseStructure(id)) return
        val activeInside = activeLayerId in LayerListModel.subtreeIds(nodes, id)
        layerOp(success = R.string.ux_groupes_fb_flattened) { e ->
            applyLimits(e)
            val rc = e.groupFlatten(id)
            if (rc > 0 && activeInside) {
                e.layerSetActive(rc)
                postMain { activeLayerId = rc }
            }
            rc
        }
    }

    /** Repli : état d'interface gardé par le moteur, sans historique ni rendu. */
    fun setGroupExpanded(id: Int, expanded: Boolean) {
        patchNode(id) { it.copy(expanded = expanded) }
        view.runOnEngine { it.groupSetExpanded(id, expanded) }
    }

    /** Visibilité ou mode d'un groupe ; verrou alpha et écrêtage n'y existent pas. */
    fun updateGroup(group: EngineNode) {
        val current = LayerListModel.find(nodes, group.id)
        val restyled = current != null && (current.opacity != group.opacity || current.blendMode != group.blendMode)
        if (restyled && refuseInLockedGroup(group.id)) return
        patchNode(group.id) { group }
        layerOp { e ->
            e.layerSetProps(group.id, group.opacity, group.blendMode, group.visible, alphaLock = false, clip = false)
        }
    }

    fun duplicateLayer(id: Int) {
        if (GroupLocks.inherited(nodes, lockedLayers, id) && refuseInLockedGroup(id)) return
        layerOp(success = R.string.fb_layer_duplicated) { e ->
            applyLimits(e)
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
        // Retirer le masque d'un calque verrouillé par son groupe changerait son rendu.
        if ((fromSelection && refuseLocked(id)) || refuseInLockedGroup(id)) return
        val message = if (fromSelection) R.string.fb_layer_mask_created else R.string.fb_layer_mask_removed
        layerOp(success = message) { it.layerSetMask(id, fromSelection) }
    }

    // ---- Masques de fusion 8 bits (évolution 19, §4) ----

    /** [mode] : `EsquisseConstants.MASK_*`. Un masque existant n'est jamais remplacé ici. */
    fun addMask(id: Int, mode: Int) {
        if (refuseLocked(id)) return
        val node = LayerListModel.find(nodes, id) ?: return
        if (!MaskModel.canAdd(node)) {
            onWarning(str(R.string.ux_masques_already))
            return
        }
        layerOp(
            success = R.string.ux_masques_fb_added,
            failure = { rc ->
                if (rc == EsquisseConstants.ES_ERR_STATE && mode == EsquisseConstants.MASK_FROM_SELECTION) {
                    R.string.ux_masques_need_selection
                } else {
                    0
                }
            },
        ) { it.maskAdd(id, mode) }
    }

    /** [apply] : cuit le masque dans les pixels du calque (refusé sur un groupe et sur un calque verrouillé). */
    fun removeMask(id: Int, apply: Boolean) {
        val node = LayerListModel.find(nodes, id) ?: return
        if (apply && !MaskModel.canApply(node)) {
            onWarning(str(R.string.ux_masques_apply_unavailable_group))
            return
        }
        if ((apply && refuseLocked(id)) || refuseInLockedGroup(id)) return
        if (apply && node.isVector) {
            onWarning(str(R.string.ux_vector_err_pixels))
            return
        }
        layerOp(
            success = if (apply) R.string.ux_masques_fb_applied else R.string.ux_masques_fb_removed,
            failure = projectedFailure(id),
        ) {
            it.maskRemove(id, apply)
        }
    }

    fun invertMask(id: Int) {
        if (refuseLocked(id)) return
        layerOp(success = R.string.ux_masques_fb_inverted) { it.maskInvert(id) }
    }

    fun setMaskEnabled(id: Int, enabled: Boolean) {
        if (refuseLocked(id)) return
        patchNode(id) { it.copy(maskEnabled = enabled) }
        layerOp(success = if (enabled) R.string.ux_masques_fb_enabled else R.string.ux_masques_fb_disabled) {
            it.maskSetEnabled(id, enabled)
        }
    }

    /** Les traits, la gomme et le remplissage modifient désormais le masque de [id]. */
    fun editMask(id: Int) {
        val node = LayerListModel.find(nodes, id) ?: return
        if (!node.hasMask) return
        view.runOnEngine(redraw = true) { e ->
            val selected = if (node.isGroup) EsquisseConstants.ES_OK else e.layerSetActive(id)
            var rc = selected
            if (rc >= 0) rc = e.editTargetSetNode(id)
            if (rc >= 0) {
                maskCarrier = id
                rc = e.editTargetSet(EsquisseConstants.TARGET_MASK)
            }
            val editing = e.editTargetGet() == EsquisseConstants.TARGET_MASK
            val carrier = maskCarrier
            postMain {
                if (selected >= 0 && !node.isGroup) activeLayerId = id
                maskEditNodeId = if (editing) carrier else 0
                report(rc)
            }
        }
    }

    /** Retour aux pixels du calque actif. */
    fun editPixels() = showPixels()

    private fun showPixels(layerId: Int? = null) {
        view.runOnEngine(redraw = true) { e ->
            val rc = e.editTargetSet(EsquisseConstants.TARGET_PIXELS)
            val selected = if (rc >= 0 && layerId != null) e.layerSetActive(layerId) else rc
            if (rc >= 0) maskCarrier = 0
            postMain {
                if (rc >= 0) maskEditNodeId = 0
                report(selected)
            }
        }
    }

    fun mergeLayerDown(id: Int) {
        val below = LayerListModel.mergeDownTarget(nodes, id)
        if (refuseLocked(id) || (below != null && refuseLocked(below.id))) return
        layerOp(success = R.string.fb_layer_merged, failure = projectedFailure(id, below?.id ?: id)) { e ->
            val target = LayerListModel.mergeDownTarget(e.nodes(), id)
            val rc = e.layerMergeDown(id)
            if (rc >= 0 && (maskCarrier == id || (target != null && maskCarrier == target.id))) {
                maskCarrier = 0
            }
            // Le calque fusionné disparaît : le moteur rend actif celui qui l'a reçu, le contrôleur doit suivre.
            if (rc >= 0 && target != null) postMain { if (activeLayerId == id) activeLayerId = target.id }
            rc
        }
    }

    fun clearLayer(id: Int) {
        if (refuseLocked(id)) return
        layerOp(success = R.string.fb_layer_cleared, failure = projectedFailure(id)) { it.layerClear(id) }
    }

    fun flipLayer(id: Int, horizontal: Boolean) {
        if (refuseLocked(id)) return
        layerOp(success = R.string.fb_layer_flipped, failure = projectedFailure(id)) { it.layerFlip(id, horizontal) }
    }

    fun toggleReferenceLayer(id: Int) {
        val next = if (referenceLayerId == id) -1 else id
        referenceLayerId = next
        layerOp(redraw = false) { it.setReferenceLayer(next) }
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

    /** Le calque actif, ou le masque en cours d'édition, est verrouillé (lui-même ou par un groupe). */
    val activeLayerLocked: Boolean
        get() = isLocked(activeLayerId) || (maskEditNodeId != 0 && isLocked(maskEditNodeId))

    /** Verrou de la cible d'un trait : le masque en édition, sinon le calque actif. */
    val strokeLocked: Boolean get() = GroupLocks.strokeRefused(nodes, lockedLayers, activeLayerId, maskEditNodeId)

    fun isLocked(id: Int): Boolean = GroupLocks.isLocked(nodes, lockedLayers, id)

    /** Refus d'une modification de [id] verrouillé : avertit et renvoie true. */
    internal fun refuseLocked(id: Int): Boolean =
        warnIf(isLocked(id), if (GroupLocks.inherited(nodes, lockedLayers, id)) R.string.fb_layer_locked_by_group else R.string.fb_layer_is_locked)

    /** Refus d'un changement de réglage ou de composition dans un groupe verrouillé. */
    internal fun refuseInLockedGroup(id: Int): Boolean =
        warnIf(GroupLocks.inLockedGroup(nodes, lockedLayers, id), R.string.fb_layer_locked_by_group)

    /** Refus de déplacer, supprimer, dissoudre ou aplatir ce qu'un groupe verrouillé protège. */
    internal fun refuseStructure(id: Int): Boolean =
        warnIf(GroupLocks.protectsStructure(nodes, lockedLayers, id), R.string.fb_layer_locked_by_group)

    private fun warnIf(refused: Boolean, @androidx.annotation.StringRes message: Int): Boolean {
        if (refused) onWarning(str(message))
        return refused
    }

    fun toggleLayerLock(id: Int) {
        if (GroupLocks.inherited(nodes, lockedLayers, id)) {
            onWarning(str(R.string.fb_layer_locked_by_group))
            return
        }
        val nowLocked = id !in lockedLayers
        lockedLayers = if (nowLocked) lockedLayers + id else lockedLayers - id
        saveLayerFlags()
        val group = LayerListModel.find(nodes, id)?.isGroup == true
        val message = when {
            nowLocked -> if (group) R.string.fb_group_locked else R.string.fb_layer_locked
            else -> if (group) R.string.fb_group_unlocked else R.string.fb_layer_unlocked
        }
        onSuccess(str(message), false)
    }

    fun toggleTimelapseHidden(id: Int) {
        val hide = id !in timelapseHiddenLayers
        timelapseHiddenLayers = if (hide) timelapseHiddenLayers + id else timelapseHiddenLayers - id
        saveLayerFlags()
        onSuccess(str(if (hide) R.string.fb_layer_timelapse_hidden else R.string.fb_layer_timelapse_shown), false)
    }

    /** Refus d'une écriture sur le calque actif verrouillé, lié ou transformé : avertit et renvoie true. */
    fun refuseIfLocked(): Boolean {
        when {
            activeLayerLocked -> refuseLocked(if (maskEditNodeId != 0 && isLocked(maskEditNodeId)) maskEditNodeId else activeLayerId)
            activeLayerProjected -> onWarning(str(R.string.msg_layer_projected))
            else -> return false
        }
        return true
    }

    private fun saveLayerFlags() {
        val ids = nodes.map { it.id }.toSet()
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
            val deleted = sheetOps.discardSheet(entry)
            val dependents = if (deleted) emptyList() else sheetOps.dependentSheets(entry)
            variantTree = sheetOps.variantTree(feuillet)
            when {
                deleted -> onSuccess(str(R.string.fb_variant_deleted), false)
                dependents.isEmpty() -> onWarning(str(R.string.msg_action_failed))
                else -> onWarning(
                    context.getString(R.string.sheet_link_delete_refused, dependents.joinToString { it.meta.title }),
                )
            }
        }
    }

    // ---- Remplissage ----

    var guidedFlatsActive by mutableStateOf(false)
        private set
    internal data class GuidedFlatMark(val x: Int, val y: Int, val argb: Int, val swatch: FlatSwatch?)
    private val flatSwatchLinks = FlatSwatchLinks(feuillet.dir)

    private val mutableGuidedFlatMarks = mutableStateListOf<GuidedFlatMark>()
    internal val guidedFlatMarks: List<GuidedFlatMark> get() = mutableGuidedFlatMarks
    val guidedFlatMarkCount: Int get() = mutableGuidedFlatMarks.size

    fun setGuidedFlats(active: Boolean) {
        guidedFlatsActive = active
        mutableGuidedFlatMarks.clear()
    }

    internal fun addGuidedFlatMark(x: Float, y: Float, argb: Int, swatch: FlatSwatch? = null) {
        if (!guidedFlatsActive || guidedFlatMarkCount >= 255 || x < 0f || y < 0f) return
        mutableGuidedFlatMarks.add(GuidedFlatMark(x.toInt(), y.toInt(), argb or 0xFF000000.toInt(), swatch))
    }

    fun generateGuidedFlats(gapPx: Int, onSuccess: () -> Unit) {
        if (guidedFlatMarks.isEmpty()) return
        val snapshot = guidedFlatMarks.toList()
        val marks = IntArray(snapshot.size * 3)
        snapshot.forEachIndexed { index, mark ->
            marks[3 * index] = mark.x
            marks[3 * index + 1] = mark.y
            marks[3 * index + 2] = mark.argb
        }
        val reference = if (referenceLayerId > 0) referenceLayerId else activeLayerId
        layerOp(failure = { if (it == EsquisseConstants.ES_ERR_MEMORY) R.string.guided_flats_too_large else 0 }) { engine ->
            val rc = engine.generateGuidedFlats(reference, marks, gapPx)
            if (rc > 0) {
                val links = snapshot.mapIndexedNotNull { index, mark ->
                    mark.swatch?.let { FlatSwatchLink(rc, index + 1, it, mark.argb) }
                }
                if (links.isNotEmpty()) updateFlatSwatchLinks { it + links }
            }
            if (rc >= 0) postMain {
                setGuidedFlats(false)
                onSuccess()
            }
            rc
        }
    }

    internal fun refreshFlatSwatches(palettes: List<fr.pilmil.esquisse.color.UserPalette>) {
        val colors = palettes.flatMap { palette ->
            palette.swatchIds.zip(palette.colors).map { (id, argb) ->
                FlatSwatch(palette.id, id) to (argb or 0xFF000000.toInt())
            }
        }.toMap()
        if (colors.isEmpty()) return
        view.runOnEngine(redraw = true) { engine ->
            val changed = updateFlatSwatchLinks { links ->
                links.map { link ->
                    val color = colors[link.swatch]?.takeUnless { isLocked(link.layer) } ?: return@map link
                    link.follow(color) { from, to -> engine.recolorFlat(link.layer, link.label, from, to) }
                }
            }
            if (changed) postMain { refreshLayers() }
        }
    }

    private fun updateFlatSwatchLinks(update: (List<FlatSwatchLink>) -> List<FlatSwatchLink>): Boolean =
        runCatching {
            val current = flatSwatchLinks.read()
            val updated = update(current)
            if (updated != current) flatSwatchLinks.write(updated)
            updated != current
        }.getOrElse {
            postMain { onWarning(str(R.string.msg_save_failed)) }
            false
        }

    fun fillAt(cx: Float, cy: Float, argb: Int, settings: FillSettings) {
        if (refuseIfLocked()) return
        view.runOnEngine(redraw = true) { e ->
            e.setFillUnder(settings.underPx)
            val rc = e.fill(cx, cy, argb or 0xFF000000.toInt(), settings.tolerance, settings.gapPx, settings.referenceAll)
            postMain { report(rc) }
        }
        refreshLayers()
    }

    /** Thread moteur seulement. */
    private val colorDropSession = ColorDropSession()

    /** Thread UI seulement. */
    private val colorDropQueue = LatestOnly<ColorDropRequest> { request, done -> runColorDrop(request, done) }

    private class ColorDropRequest(
        val cx: Float,
        val cy: Float,
        val argb: Int,
        val settings: FillSettings,
        val first: Boolean,
        val layerId: Int,
        val onDone: (Boolean) -> Unit,
    )

    private data class ColorDropKey(val docDir: String, val layerId: Int, val maskTarget: Boolean)

    /**
     * Remplissage ColorDrop remplaçant l'aperçu précédent ([ColorDropSession]), pour ne laisser qu'une seule étape
     * dans l'historique. [onDone] reçoit false si rien n'est rempli ; une demande dépassée ne l'appelle pas.
     */
    fun colorDropFill(
        cx: Float,
        cy: Float,
        argb: Int,
        settings: FillSettings,
        firstInGesture: Boolean,
        onDone: (Boolean) -> Unit = {},
    ) {
        if (refuseIfLocked()) {
            onDone(false)
            return
        }
        colorDropQueue.submit(
            ColorDropRequest(cx, cy, argb, settings, firstInGesture, activeLayerId, onDone),
            immediate = firstInGesture,
        )
    }

    private fun runColorDrop(request: ColorDropRequest, done: () -> Unit) {
        view.runOnEngine(redraw = true) { e ->
            val key = colorDropKey(e, request.layerId)
            val rc = colorDropSession.fill(colorDropEngine(e, request), key, request.first)
            postMain {
                if (rc != null && rc != EsquisseConstants.ES_OK) report(rc)
                request.onDone(rc == EsquisseConstants.ES_OK)
                done()
            }
        }
        refreshLayers()
    }

    /** Annule un aperçu ColorDrop encore posé lorsque le geste sort hors toile ou est annulé. */
    fun cancelColorDropPreview() {
        colorDropQueue.clear()
        val layerId = activeLayerId
        view.runOnEngine(redraw = true) { e ->
            val key = colorDropKey(e, layerId)
            colorDropSession.cancel(colorDropEngine(e), key)
        }
        refreshLayers()
    }

    /** Clôture la session ColorDrop ; le dernier seuil demandé est d'abord appliqué. */
    fun endColorDropSession() {
        colorDropQueue.flush()
        view.runOnEngine(redraw = false) { colorDropSession.close() }
    }

    private fun colorDropKey(e: EsquisseEngine, layerId: Int) =
        ColorDropKey(feuillet.dir.absolutePath, layerId, e.editTargetGet() == EsquisseConstants.TARGET_MASK)

    private fun colorDropEngine(e: EsquisseEngine, request: ColorDropRequest? = null) =
        object : ColorDropEngine {
            override fun topStep(): Long = e.historyTopId()

            override fun fill(): Int = request?.let {
                val s = it.settings
                e.setFillUnder(s.underPx)
                e.fill(it.cx, it.cy, it.argb or 0xFF000000.toInt(), s.tolerance, s.gapPx, s.referenceAll)
            } ?: EsquisseConstants.ES_ERR_STATE

            override fun undo(): Boolean = e.undo() > 0
        }

    fun fillGradient(x0: Float, y0: Float, x1: Float, y1: Float, color0: Int, color1: Int, type: Int) {
        if (refuseIfLocked()) return
        layerOp { it.fillGradient(x0, y0, x1, y1, color0, color1, type) }
    }

    fun fillPattern(patternId: Int, scale: Float, angleDeg: Float, argb: Int) {
        if (refuseIfLocked()) return
        layerOp { it.fillPattern(patternId, scale, angleDeg, argb) }
    }

    fun liquifyStroke(
        mode: Int,
        radiusPx: Float,
        strength: Float,
        xy: FloatArray,
        nPoints: Int,
        pressure: FloatArray? = null,
    ) {
        if (refuseIfLocked()) return studio.cancelLiquifyPreview()
        studio.liquifyStroke(mode, radiusPx, strength, xy, nPoints, pressure)
    }

    /** Aperçu du geste en cours ; muet sur un calque verrouillé, le refus est dit au lever. */
    fun liquifyPreview(mode: Int, radiusPx: Float, strength: Float, gesture: LiquifyGesture, done: () -> Unit) {
        if (activeLayerLocked || activeLayerProjected) return done()
        studio.liquifyPreview(mode, radiusPx, strength, gesture.xy(), gesture.count, gesture.pressures(), done)
    }

    /** [fontAssetName] : police livrée ou identifiant d'une police importée (voir `FontCatalog`). */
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
        val activeId = activeLayerId
        if (if (newLayer) refuseInLockedGroup(activeId) else refuseLocked(activeId)) return
        studio.withFontBytes(fontAssetName) { ttf ->
            layerOp { e ->
                if (newLayer) {
                    val newId = addLayerAbove(e, activeId)
                    if (newId < 0) return@layerOp newId
                }
                e.renderText(ttf, text, x, y, fontPx, argb, align, angleDeg)
            }
        }
    }

    // ---- Photo ----

    fun importPhoto(uri: Uri, extractLine: Boolean) {
        if (refuseInLockedGroup(activeLayerId)) return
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

    fun saveExportRegion(name: String) {
        if (busyLabel != null || name.isBlank()) return
        busyLabel = str(R.string.busy_export)
        view.runOnEngine { engine ->
            val bounds = FloatArray(4)
            val ok = engine.selectionBounds(bounds) && runCatching {
                val regions = ExportRegions.read(feuillet.dir)
                regions[name.trim()] = ExportRegion(
                    bounds[0].toInt(), bounds[1].toInt(),
                    (bounds[0] + bounds[2]).toInt(), (bounds[1] + bounds[3]).toInt(),
                )
                ExportRegions.write(feuillet.dir, regions)
            }.isSuccess
            postMain {
                busyLabel = null
                if (!ok) report(EsquisseConstants.ES_ERR_ARGUMENT)
            }
        }
    }

    fun exportSavedRegions() {
        if (busyLabel != null) return
        busyLabel = str(R.string.busy_export)
        val stamp = System.currentTimeMillis()
        val destination = exportDir()
        view.runOnEngine { engine ->
            val files = mutableListOf<File>()
            val rc = runCatching {
                val regions = ExportRegions.read(feuillet.dir)
                var status = if (regions.isEmpty()) EsquisseConstants.ES_ERR_ARGUMENT else EsquisseConstants.ES_OK
                for ((index, entry) in regions.entries.withIndex()) {
                    val (name, region) = entry
                    val label = name.replace(Regex("[^\\p{L}\\p{N}_-]"), "_").take(40)
                    val file = File(destination, "${safeName()}_${stamp}_${index + 1}_$label.png")
                    files.add(file)
                    status = engine.exportPngRegion(file.absolutePath, region.left, region.top, region.right, region.bottom)
                    if (status != EsquisseConstants.ES_OK) break
                }
                status
            }.getOrDefault(EsquisseConstants.ES_ERR_IO)
            postMain {
                busyLabel = null
                if (rc == EsquisseConstants.ES_OK && files.all { it.isFile }) {
                    shareRegions(files)
                } else {
                    files.forEach { it.delete() }
                    report(if (rc >= 0) EsquisseConstants.ES_ERR_IO else rc)
                }
            }
        }
    }

    private fun shareRegions(files: List<File>) {
        val authority = "${context.packageName}.fileprovider"
        val uris = ArrayList(files.map { FileProvider.getUriForFile(context, authority, it) })
        val send = Intent(Intent.ACTION_SEND_MULTIPLE).apply {
            type = ExportFormat.PNG.mime
            putParcelableArrayListExtra(Intent.EXTRA_STREAM, uris)
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        }
        context.startActivity(
            Intent.createChooser(send, str(R.string.atelier_export_share)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
        )
    }

    fun exportSelectedRegion() {
        if (busyLabel != null) return
        val out = File(exportDir(), "${safeName()}_zone_${System.currentTimeMillis()}.png")
        busyLabel = str(R.string.busy_export)
        view.runOnEngine { engine ->
            val bounds = FloatArray(4)
            val rc = if (engine.selectionBounds(bounds)) {
                engine.exportPngRegion(
                    out.absolutePath,
                    kotlin.math.floor(bounds[0]).toInt().coerceIn(0, engine.canvasWidth),
                    kotlin.math.floor(bounds[1]).toInt().coerceIn(0, engine.canvasHeight),
                    kotlin.math.ceil(bounds[0] + bounds[2]).toInt().coerceIn(0, engine.canvasWidth),
                    kotlin.math.ceil(bounds[1] + bounds[3]).toInt().coerceIn(0, engine.canvasHeight),
                )
            } else {
                EsquisseConstants.ES_ERR_ARGUMENT
            }
            postMain {
                busyLabel = null
                if (rc == EsquisseConstants.ES_OK && out.isFile) {
                    offer(out, ExportFormat.PNG.mime)
                } else {
                    out.delete()
                    report(if (rc >= 0) EsquisseConstants.ES_ERR_IO else rc)
                }
            }
        }
    }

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
                ExportFormat.SVG -> exportSvg(e, out, pngPaper)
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

    private fun exportSvg(e: EsquisseEngine, out: File, paper: ExportPaper.Options): Int {
        e.setPresentOptions(paper.paperArgb, paper.grain, false, 0, 0f, 0)
        val flags = EsquisseConstants.SVG_EXPORT_VECTORIZE_JOURNAL or
            EsquisseConstants.SVG_EXPORT_EMBED_RASTER or
            (if (paper.withPaper) EsquisseConstants.SVG_EXPORT_WITH_PAPER else 0)
        return try {
            e.exportSvg(out.absolutePath, flags)
        } finally {
            applyTo(e)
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

    // ---- Preuve d'authenticité (opt-in) ----

    private val keystoreSigner by lazy { AndroidKeystoreSigner() }
    private val masterKey by lazy { AtelierMasterKey(context) }
    private val proofExporter by lazy { ProofExporter(keystoreSigner, masterKey) }
    private val proofRandom by lazy { SecureRandom() }

    @Volatile
    private var lastSealedProofDigestHex: String? = null

    private fun digestTrackingFile(): File =
        File(File(context.filesDir, AtelierMasterKey.PROVENANCE_DIR), "digest_${feuillet.meta.id}.txt")

    private fun saveLastProofDigest(digestHex: String) {
        if (digestHex.isBlank()) return
        lastSealedProofDigestHex = digestHex
        runCatching {
            val file = digestTrackingFile()
            file.parentFile?.mkdirs()
            LibraryRepository.atomicWriteBytes(file, digestHex.toByteArray(Charsets.UTF_8))
        }
    }

    private fun readLastProofDigest(): String? {
        lastSealedProofDigestHex?.takeIf { it.length == 64 }?.let { return it }
        val stored = runCatching { digestTrackingFile().readText(Charsets.UTF_8).trim() }.getOrNull()
            ?.takeIf { it.length == 64 }
        if (stored != null) lastSealedProofDigestHex = stored
        return stored
    }

    private fun androidPlatformLabel(): String = "Android ${Build.VERSION.RELEASE}"

    private fun buildAttestationChallenge(hardwareAttestation: Boolean): ByteArray? =
        if (hardwareAttestation) ByteArray(32).also { proofRandom.nextBytes(it) } else null

    fun exportWithProvenance(
        format: ExportFormat,
        withPaper: Boolean = true,
        embedXmp: Boolean = false,
        hardwareAttestation: Boolean = false,
    ) {
        if (format != ExportFormat.PNG && format != ExportFormat.ORA) {
            export(format, withPaper)
            return
        }
        val out = File(exportDir(), "${safeName()}_${System.currentTimeMillis() % 100000}.${format.ext}")
        busyLabel = str(R.string.busy_export)
        val pngPaper = ExportPaper.forPng(
            feuillet.meta.copy(paperColorArgb = paperArgb, paperGrain = paperGrain),
            withPaper,
        )
        val challenge = buildAttestationChallenge(hardwareAttestation)
        val platform = androidPlatformLabel()
        val version = BuildConfig.VERSION_NAME
        view.runOnEngine { e ->
            e.setPresentOptions(pngPaper.paperArgb, pngPaper.grain, false, 0, 0f, 0)
            val rc = try {
                when (format) {
                    ExportFormat.PNG -> proofExporter.exportPngWithProvenance(
                        engine = e,
                        outFile = out,
                        engineVersion = version,
                        platform = platform,
                        withPaper = pngPaper.withPaper,
                        paperTextureCode = paperTexture.code,
                        embedXmp = embedXmp,
                        attestationChallenge = challenge,
                    )
                    ExportFormat.ORA -> proofExporter.exportOraWithProvenance(
                        engine = e,
                        outFile = out,
                        engineVersion = version,
                        platform = platform,
                        withPaper = pngPaper.withPaper,
                        paperTextureCode = paperTexture.code,
                        attestationChallenge = challenge,
                    )
                    else -> EsquisseConstants.ES_ERR_ARGUMENT
                }
            } finally {
                applyTo(e)
            }
            if (rc == EsquisseConstants.ES_OK && out.isFile) {
                val envJson = when (format) {
                    ExportFormat.PNG -> DefaultProvenanceNativeAdapter.inspectPng(out.absolutePath)?.proofJson
                    ExportFormat.ORA -> DefaultProvenanceNativeAdapter.inspectOra(out.absolutePath)?.proofJson
                    else -> null
                }
                envJson?.let { ProvenanceEnvelope.parseOrNull(it)?.proofDigestSha256 }
                    ?.let(::saveLastProofDigest)
            }
            postMain {
                busyLabel = null
                if (rc == EsquisseConstants.ES_OK && out.isFile) {
                    if (format == ExportFormat.ORA) share(out, format.mime) else offer(out, format.mime)
                } else {
                    out.delete()
                    if (rc == EsquisseConstants.ES_ERR_UNSUPPORTED) {
                        onWarning(str(R.string.prov_export_unsupported_sheet))
                    } else {
                        report(if (rc >= 0) EsquisseConstants.ES_ERR_IO else rc)
                    }
                }
            }
        }
    }

    private data class SealedProofData(
        val manifestBytes: ByteArray,
        val envelope: ProvenanceEnvelope,
    )

    private fun sealedCacheDir(): File = File(context.filesDir, AtelierMasterKey.PROVENANCE_DIR)
    private fun sealedProofFile(): File = File(sealedCacheDir(), "sealed_proof_${feuillet.meta.id}.json")

    private fun prepareSealedProof(hardwareAttestation: Boolean): Result<SealedProofData> {
        val pngPaper = ExportPaper.forPng(
            feuillet.meta.copy(paperColorArgb = paperArgb, paperGrain = paperGrain),
            withPaper = true,
        )
        val summary = callOnEngine { e -> e.provenanceGetSummary() }
        val stateKey = if (summary != null && summary.state == EsquisseEngine.PROVENANCE_CHAINED) {
            val headHex = EcDsaEncoding.hexEncode(summary.chainHeadSha256)
            "$headHex|${summary.lastSeq}|${pngPaper.withPaper}|${paperTexture.code}|$hardwareAttestation"
        } else {
            null
        }
        if (stateKey != null) {
            val cached = runCatching {
                val sf = sealedProofFile()
                if (!sf.isFile) return@runCatching null
                val obj = SimpleJson.parseObjectOrNull(sf.readText(Charsets.UTF_8)) ?: return@runCatching null
                if (obj["state_key"] != stateKey) return@runCatching null
                val mB64 = obj["manifest_b64"] as? String ?: return@runCatching null
                val envJson = obj["envelope_json"] as? String ?: return@runCatching null
                val mBytes = EcDsaEncoding.base64UrlDecodeOrNull(mB64) ?: return@runCatching null
                val env = ProvenanceEnvelope.parseOrNull(envJson) ?: return@runCatching null
                if (mBytes.isEmpty()) return@runCatching null
                saveLastProofDigest(env.proofDigestSha256)
                SealedProofData(mBytes, env)
            }.getOrNull()
            if (cached != null) return Result.success(cached)
        }

        val tmpPng = File(exportDir(), "prov_tmp_${System.nanoTime()}.png")
        return try {
            val exportRc = callOnEngine { e ->
                e.setPresentOptions(pngPaper.paperArgb, pngPaper.grain, false, 0, 0f, 0)
                try {
                    e.exportPng(tmpPng.absolutePath, pngPaper.withPaper)
                } finally {
                    applyTo(e)
                }
            } ?: return Result.failure(IOException(str(R.string.msg_action_failed)))
            if (exportRc != EsquisseConstants.ES_OK || !tmpPng.isFile) {
                return Result.failure(IOException(str(R.string.prov_export_failed)))
            }
            val inspected = DefaultProvenanceNativeAdapter.inspectPng(tmpPng.absolutePath)
                ?: return Result.failure(IOException(str(R.string.prov_export_failed)))
            val canonicalPx = EcDsaEncoding.hexDecodeOrNull(inspected.canonicalPixelsSha256)
            val artifactSha = EcDsaEncoding.hexDecodeOrNull(inspected.artifactSha256)
            if (canonicalPx == null || canonicalPx.size != 32 || artifactSha == null || artifactSha.size != 32) {
                return Result.failure(IOException(str(R.string.prov_export_failed)))
            }
            val prep = callOnEngine { e ->
                e.provenancePrepareManifest(
                    engineVersion = BuildConfig.VERSION_NAME,
                    platform = androidPlatformLabel(),
                    withPaper = pngPaper.withPaper,
                    paperTextureCode = paperTexture.code,
                    canonicalPixelsSha256 = canonicalPx,
                    phash64 = inspected.phash64.toLong(),
                    dhash64 = inspected.dhash64.toLong(),
                    artifactFormat = "png",
                    artifactSha256 = artifactSha,
                )
            } ?: return Result.failure(IOException(str(R.string.msg_action_failed)))
            if (prep.rc == EsquisseConstants.ES_ERR_UNSUPPORTED) {
                return Result.failure(IllegalStateException(str(R.string.prov_export_unsupported_sheet)))
            }
            val manifestBytes = prep.manifestBytes
                ?: return Result.failure(IOException(str(R.string.prov_export_failed)))
            val challenge = buildAttestationChallenge(hardwareAttestation)
            val envelope = proofExporter.buildSignedEnvelope(
                manifestBytes = manifestBytes,
                attestationChallenge = challenge,
            )
            saveLastProofDigest(envelope.proofDigestSha256)
            if (stateKey != null) {
                runCatching {
                    sealedCacheDir().mkdirs()
                    val cacheJson = SimpleJson.formatCompactObject(
                        linkedMapOf(
                            "state_key" to stateKey,
                            "manifest_b64" to EcDsaEncoding.base64UrlEncode(manifestBytes),
                            "envelope_json" to envelope.toJson(pretty = false),
                        ),
                    )
                    LibraryRepository.atomicWriteBytes(sealedProofFile(), cacheJson.toByteArray(Charsets.UTF_8))
                }
            }
            Result.success(SealedProofData(manifestBytes, envelope))
        } finally {
            tmpPng.delete()
        }
    }

    private fun collectFeuilletAssets(): Map<String, File> {
        val result = linkedMapOf<String, File>()
        val flatAssetsDir = File(feuillet.dir, CarnetArchivePaths.ASSETS_DIR)
        if (flatAssetsDir.isDirectory) {
            flatAssetsDir.listFiles()?.filter { it.isFile }?.sortedBy { it.name }?.forEach { file ->
                result[file.name] = file
            }
        }
        // Sous-dossiers lus à la racine du ZIP par ProvenanceReplay.cpp et esquisse_verify.
        for (subdirName in listOf("imports", "fonts", "tips")) {
            val dir = File(feuillet.dir, subdirName)
            if (!dir.isDirectory) continue
            dir.walkTopDown()
                .filter { it.isFile }
                .sortedBy { it.invariantSeparatorsPath }
                .forEach { file ->
                    val rel = file.relativeTo(feuillet.dir).invariantSeparatorsPath
                    if (ProofArchiveBuilder.isSafeZipPath(rel)) {
                        result[rel] = file
                    }
                }
        }
        return result
    }

    private fun writeFileToUri(src: File, uri: Uri) {
        val out = context.contentResolver.openOutputStream(uri)
            ?: throw IOException("Flux de sortie indisponible")
        out.use { dst ->
            src.inputStream().buffered().use { input ->
                input.copyTo(dst)
            }
        }
    }

    fun exportProofBundleToUri(
        uri: Uri,
        includeJournal: Boolean,
        hardwareAttestation: Boolean,
        onDone: (Boolean, String?) -> Unit,
    ) {
        busyLabel = str(R.string.busy_export)
        ioScope.launch {
            val tmpBundle = File(exportDir(), "bundle_${System.nanoTime()}.esqproof")
            val result = runCatching {
                if (includeJournal) {
                    callOnEngine { e -> e.docCheckpoint() }
                }
                val sealed = prepareSealedProof(hardwareAttestation).getOrThrow()
                val journalFile = if (includeJournal) {
                    File(feuillet.dir, ProofExporter.JOURNAL_FILE).takeIf { it.isFile }
                } else {
                    null
                }
                val assets = if (includeJournal) collectFeuilletAssets() else emptyMap()
                proofExporter.exportProofBundle(
                    outFile = tmpBundle,
                    input = ProofBundleExportInput(
                        manifestBytes = sealed.manifestBytes,
                        envelope = sealed.envelope,
                        journalFile = journalFile,
                        assetFiles = assets,
                    ),
                    feuilletDir = feuillet.dir,
                )
                writeFileToUri(tmpBundle, uri)
            }
            tmpBundle.delete()
            if (result.isFailure) {
                runCatching { DocumentsContract.deleteDocument(context.contentResolver, uri) }
            }
            withContext(Dispatchers.Main) {
                busyLabel = null
                result.fold(
                    onSuccess = {
                        fr.pilmil.esquisse.feedback.ReviewPrompt.exported(context)
                        onSuccess(str(R.string.prov_export_saved), false)
                        onDone(true, null)
                    },
                    onFailure = { err ->
                        val msg = err.localizedMessage ?: str(R.string.prov_export_failed)
                        onWarning(msg)
                        onDone(false, msg)
                    },
                )
            }
        }
    }

    fun exportProofJsonToUri(
        uri: Uri,
        hardwareAttestation: Boolean,
        onDone: (Boolean, String?) -> Unit,
    ) {
        busyLabel = str(R.string.busy_export)
        ioScope.launch {
            val tmpJson = File(exportDir(), "proof_${System.nanoTime()}.esqproof.json")
            val result = runCatching {
                val sealed = prepareSealedProof(hardwareAttestation).getOrThrow()
                proofExporter.exportLightweightProofJson(tmpJson, sealed.envelope, pretty = true)
                writeFileToUri(tmpJson, uri)
            }
            tmpJson.delete()
            if (result.isFailure) {
                runCatching { DocumentsContract.deleteDocument(context.contentResolver, uri) }
            }
            withContext(Dispatchers.Main) {
                busyLabel = null
                result.fold(
                    onSuccess = {
                        fr.pilmil.esquisse.feedback.ReviewPrompt.exported(context)
                        onSuccess(str(R.string.prov_export_saved), false)
                        onDone(true, null)
                    },
                    onFailure = { err ->
                        val msg = err.localizedMessage ?: str(R.string.prov_export_failed)
                        onWarning(msg)
                        onDone(false, msg)
                    },
                )
            }
        }
    }

    fun exportRawJournalToUri(
        uri: Uri,
        onDone: (Boolean, String?) -> Unit,
    ) {
        busyLabel = str(R.string.busy_export)
        ioScope.launch {
            val tmpLog = File(exportDir(), "journal_${System.nanoTime()}.esqlog")
            val result = runCatching {
                callOnEngine { e -> e.docCheckpoint() }
                proofExporter.exportRawJournal(feuillet.dir, tmpLog)
                writeFileToUri(tmpLog, uri)
            }
            tmpLog.delete()
            if (result.isFailure) {
                runCatching { DocumentsContract.deleteDocument(context.contentResolver, uri) }
            }
            withContext(Dispatchers.Main) {
                busyLabel = null
                result.fold(
                    onSuccess = {
                        fr.pilmil.esquisse.feedback.ReviewPrompt.exported(context)
                        onSuccess(str(R.string.prov_export_saved), false)
                        onDone(true, null)
                    },
                    onFailure = { err ->
                        val msg = err.localizedMessage ?: str(R.string.prov_export_failed)
                        onWarning(msg)
                        onDone(false, msg)
                    },
                )
            }
        }
    }

    fun exportTsqToUri(
        uri: Uri,
        hardwareAttestation: Boolean,
        onDone: (Boolean, String?) -> Unit,
    ) {
        busyLabel = str(R.string.busy_export)
        ioScope.launch {
            val tmpTsq = File(exportDir(), "req_${System.nanoTime()}.tsq")
            val result = runCatching {
                val sealed = prepareSealedProof(hardwareAttestation).getOrThrow()
                proofExporter.exportTsq(sealed.envelope.proofDigestSha256, tmpTsq)
                writeFileToUri(tmpTsq, uri)
            }
            tmpTsq.delete()
            if (result.isFailure) {
                runCatching { DocumentsContract.deleteDocument(context.contentResolver, uri) }
            }
            withContext(Dispatchers.Main) {
                busyLabel = null
                result.fold(
                    onSuccess = {
                        fr.pilmil.esquisse.feedback.ReviewPrompt.exported(context)
                        onSuccess(str(R.string.prov_export_saved), false)
                        onDone(true, null)
                    },
                    onFailure = { err ->
                        val msg = err.localizedMessage ?: str(R.string.prov_export_failed)
                        onWarning(msg)
                        onDone(false, msg)
                    },
                )
            }
        }
    }

    fun importTimestampReceiptFromUri(
        uri: Uri,
        displayName: String,
        onDone: (Result<ImportedReceiptResult>) -> Unit,
    ) {
        busyLabel = str(R.string.busy_import)
        ioScope.launch {
            val result = runCatching {
                val bytes = context.contentResolver.openInputStream(uri)?.use { input ->
                    val out = java.io.ByteArrayOutputStream()
                    val buf = ByteArray(16 * 1024)
                    var total = 0
                    while (true) {
                        val n = input.read(buf)
                        if (n < 0) break
                        total += n
                        if (total > MAX_RECEIPT_BYTES) {
                            throw IOException("Reçu d'horodatage trop volumineux")
                        }
                        out.write(buf, 0, n)
                    }
                    out.toByteArray()
                } ?: throw IOException("Flux d'entrée indisponible")
                val digestHex = readLastProofDigest()
                    ?: prepareSealedProof(hardwareAttestation = false).getOrNull()?.envelope?.proofDigestSha256
                    ?: throw IllegalStateException(str(R.string.prov_no_digest_yet))
                proofExporter.importTimestampReceipt(
                    feuilletDir = feuillet.dir,
                    fileName = displayName,
                    receiptBytes = bytes,
                    expectedProofDigestHex = digestHex,
                ).getOrThrow()
            }
            withContext(Dispatchers.Main) {
                busyLabel = null
                result.onSuccess { imported ->
                    onSuccess(context.getString(R.string.prov_receipt_imported_fmt, imported.entry.kind), false)
                }.onFailure {
                    onWarning(str(R.string.prov_receipt_import_failed))
                }
                onDone(result)
            }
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
                if (ok) fr.pilmil.esquisse.feedback.ReviewPrompt.exported(context)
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
                lower.endsWith(".svg") -> "svg"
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

    /** Importe un fichier `.svg` (max 8 Mo) comme nouveau calque vectoriel dans le feuillet ouvert. */
    fun importSvgLayer(uri: Uri, scope: kotlinx.coroutines.CoroutineScope) {
        if (refuseInLockedGroup(activeLayerId)) return
        busyLabel = str(R.string.busy_import)
        scope.launch(Dispatchers.IO) {
            val tmp = File(exportDir(), "import_layer_${System.nanoTime()}.svg")
            var totalBytes = 0L
            var tooLarge = false
            val copied = runCatching {
                val input = context.contentResolver.openInputStream(uri) ?: return@runCatching false
                input.use { src ->
                    tmp.outputStream().use { dst ->
                        val buf = ByteArray(16 * 1024)
                        while (true) {
                            val n = src.read(buf)
                            if (n <= 0) break
                            totalBytes += n
                            if (totalBytes > MAX_SVG_IMPORT_BYTES) {
                                tooLarge = true
                                return@runCatching false
                            }
                            dst.write(buf, 0, n)
                        }
                    }
                }
                totalBytes > 0L
            }.getOrDefault(false)
            if (!copied) {
                tmp.delete()
                withContext(Dispatchers.Main) {
                    busyLabel = null
                    onWarning(str(if (tooLarge) R.string.ux_vector_err_too_large else R.string.ux_vector_err_invalid))
                }
                return@launch
            }
            view.runOnEngine(redraw = true) { e ->
                val rc = e.importSvgLayer(tmp.absolutePath)
                tmp.delete()
                postMain {
                    busyLabel = null
                    if (rc > 0) {
                        activeLayerId = rc
                        onSuccess(str(R.string.ux_vector_fb_imported), true)
                    } else {
                        onWarning(str(if (rc == EsquisseConstants.ES_ERR_LIMIT) R.string.ux_vector_err_too_large else R.string.ux_vector_err_invalid))
                    }
                }
                if (rc > 0) refreshLayers()
            }
        }
    }

    // ---- Atelier à deux hors ligne ----

    /** Reprend, en calques ajoutés, ce qu'une autre copie de ce dessin (archive `.esqj`) a changé. */
    fun mergePeerCopy(uri: Uri, scope: kotlinx.coroutines.CoroutineScope) {
        busyLabel = str(R.string.busy_import)
        val width = view.canvasWidthPx
        val height = view.canvasHeightPx
        scope.launch(Dispatchers.IO) {
            val staging = File(exportDir(), "peer_${System.nanoTime()}")
            val title = runCatching {
                check(staging.mkdirs())
                val input = context.contentResolver.openInputStream(uri) ?: error("flux absent")
                input.use { sheetOps.unpackPeerArchive(it, staging, width, height) }
            }.getOrElse { error ->
                staging.deleteRecursively()
                if (error is kotlinx.coroutines.CancellationException) throw error
                val canvas = (error as? JournalArchiveException)?.reason ==
                    JournalArchiveException.Reason.CANVAS_UNSUPPORTED
                withContext(Dispatchers.Main) {
                    busyLabel = null
                    onWarning(str(if (canvas) R.string.peer_merge_canvas else journalArchiveErrorRes(error)))
                }
                return@launch
            }
            view.runOnEngine(redraw = true) { e ->
                val counts = IntArray(5)
                val rc = e.mergePeer(staging.absolutePath, title, counts)
                staging.deleteRecursively()
                postMain {
                    busyLabel = null
                    reportPeerMerge(rc, PeerMergeReport.of(counts))
                }
                refreshLayers()
            }
        }
    }

    private fun reportPeerMerge(rc: Int, report: PeerMergeReport) {
        if (rc < 0) {
            val message = when (rc) {
                EsquisseConstants.ES_ERR_ARGUMENT -> R.string.peer_merge_unrelated
                EsquisseConstants.ES_ERR_UNSUPPORTED -> R.string.peer_merge_canvas
                EsquisseConstants.ES_ERR_LIMIT -> R.string.peer_merge_layers
                EsquisseConstants.ES_ERR_CORRUPTED -> R.string.journal_error_corrupted
                else -> R.string.journal_error_io
            }
            onWarning(str(message))
            return
        }
        val text = report.lines().joinToString(" · ") { (res, count) -> context.getString(res, count) }
        if (text.isEmpty()) onMessage(str(R.string.peer_merge_nothing)) else onSuccess(text, report.undoable)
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

    /** Calque actif verrouillé, lui-même ou par l'un de ses dossiers. */
    private val strokeEraserLocked: Boolean get() = lockedInTree(activeLayerId, lockedLayers, nodes)

    fun findStroke(x: Float, y: Float, tolerance: Float, onResult: (Int) -> Unit) {
        if (strokeEraserLocked) {
            onWarning(str(R.string.fb_layer_is_locked))
            onResult(0)
            return
        }
        view.runOnEngine { e ->
            val step = e.historyStrokeAt(x, y, tolerance)
            postMain { onResult(step) }
        }
    }

    /** Vignette du document à sa dernière étape, demandée au moteur : [historyCount] peut retarder d'un trait. */
    fun requestCurrentPreview(maxSide: Int, onReady: (Bitmap?) -> Unit) {
        view.runOnEngine { e ->
            val step = e.historyCount()
            postMain { requestPreview(step, maxSide, onReady) }
        }
    }

    private class RemovalPreview(val step: Int, val keep: Float, val maxSide: Int, val onReady: (Int, Bitmap?) -> Unit)

    // Chaque aperçu rejoue le journal : seul le dernier choix en attente est calculé.
    private val removalPreview = LatestRequest<RemovalPreview>()

    fun cancelStrokeRemovalPreview() = removalPreview.clear()

    /** Vignette du document tel qu'il serait après [removeStroke] ; rien n'est écrit. */
    fun previewStrokeRemoval(step: Int, keep: Float, maxSide: Int, onReady: (Int, Bitmap?) -> Unit) {
        val request = RemovalPreview(step, keep, maxSide, onReady)
        removalPreview.put(request)
        view.runOnEngine { e -> removalPreview.take()?.let { serveRemovalPreview(e, it) } }
    }

    private fun serveRemovalPreview(e: EsquisseEngine, request: RemovalPreview) {
        with(request) {
            val raw = ByteArray(maxSide * maxSide * 4)
            val (rc, dims) = e.historySelectivePreview(step, keep, maxSide, raw)
            val bmp = dims?.let { (w, h) ->
                Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888).also {
                    it.copyPixelsFromBuffer(ByteBuffer.wrap(raw, 0, w * h * 4))
                    it.setHasAlpha(false)
                }
            }
            postMain { onReady(rc, bmp) }
        }
    }

    fun removeStroke(target: StrokeRemovalTarget, keep: Float) {
        if (lockedInTree(target.layerId, lockedLayers, nodes) || target.layerId != activeLayerId) return
        view.runOnEngine(redraw = true) { e ->
            val current = e.historyStrokeAt(target.x, target.y, target.tolerance)
            val rc = if (current == target.step) e.historySelectiveFade(current, keep) else EsquisseConstants.ES_ERR_STATE
            if (rc == EsquisseConstants.ES_OK) refreshLayers()
            postMain {
                if (rc == EsquisseConstants.ES_OK) {
                    val message = if (keep > 0f) R.string.fb_step_faded_fmt else R.string.fb_step_removed_fmt
                    onSuccess(context.getString(message, target.step), true)
                } else {
                    report(rc)
                }
            }
        }
    }

    fun selectiveUndo(step: Int, onDone: (Boolean) -> Unit) {
        // Le verrou porte sur le calque de l'étape, qui n'est pas forcément le calque actif.
        val locked = lockedLayers
        val parents = nodes.associate { it.id to it.parentId }
        view.runOnEngine(redraw = true) { e ->
            val rc = unlessLocked(e.historyStepLayer(step), locked, parents) { e.historySelectiveUndo(step) }
            if (rc == EsquisseConstants.ES_OK) {
                refreshLayers()
            }
            postMain {
                when (rc) {
                    null -> onWarning(str(R.string.fb_layer_is_locked))
                    EsquisseConstants.ES_OK -> onSuccess(context.getString(R.string.fb_step_removed_fmt, step), true)
                    else -> report(rc)
                }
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

    /** Variante où le trait de l'étape [step] prend la couleur courante, ou la taille courante. */
    fun restyleStroke(step: Int, recolor: Boolean, scope: kotlinx.coroutines.CoroutineScope) {
        val argb = if (recolor) view.brushColorArgb else 0
        val radius = if (recolor) 0f else view.brushRadiusPx
        createVariant(step, "", scope) { e, dir -> e.historyRestyleFork(step, argb, radius, dir) }
    }

    /** Étape dont on est en train de nommer la nouvelle variante, null hors dialogue. */
    var variantNameStep by mutableStateOf<Int?>(null)

    fun createVariant(
        step: Int,
        name: String,
        scope: kotlinx.coroutines.CoroutineScope,
        restyle: ((EsquisseEngine, String) -> Int)? = null,
    ) {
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
            val named = draft.copy(meta = draft.meta.copy(branchName = variantName(name, draft.meta.branchName)))
            view.runOnEngine { e ->
                val rc = restyle?.invoke(e, draft.dir.absolutePath) ?: e.historyFork(step, draft.dir.absolutePath)
                postMain {
                    scope.launch variantResult@{
                        var published: FeuilletEntry? = null
                        try {
                            if (rc >= 0) published = sheetOps.publishVariant(named)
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
                            when {
                                restyle != null && rc == EsquisseConstants.ES_ERR_ARGUMENT ->
                                    onWarning(str(R.string.restyle_not_stroke))
                                restyle != null && rc == EsquisseConstants.ES_ERR_UNSUPPORTED ->
                                    onWarning(str(R.string.restyle_frozen))
                                else -> report(if (rc < 0) rc else EsquisseConstants.ES_ERR_IO)
                            }
                            return@variantResult
                        }
                        ArrivalMessages.post(
                            if (restyle != null) {
                                context.getString(R.string.restyle_done_fmt, rc)
                            } else {
                                context.getString(
                                    R.string.fb_variant_created_fmt,
                                    sheet.meta.branchName ?: sheet.meta.title,
                                    step,
                                )
                            },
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
                val ordered = if (onlyThisSheet) listOf(repo.findFeuillet(feuillet.carnetId, feuillet.meta.id) ?: feuillet) else HeadlessSheetBands.orderedSheets(repo, feuillet.carnetId)
                val sheets = ordered.map { sheet ->
                    val source: BandSource = if (sheet.meta.id == feuillet.meta.id) {
                        MainEngineBands(view.canvasWidthPx, view.canvasHeightPx)
                    } else {
                        HeadlessSheetBands(sheet)
                    }
                    PdfSheetInput(sheet.meta.title, source, sheet.meta.physicalPaper)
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
                if (rc == EsquisseConstants.ES_OK && !cancelFlag.get()) {
                    fr.pilmil.esquisse.feedback.ReviewPrompt.exported(context)
                    onSuccess(str(R.string.msg_pdf_done), false)
                }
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

    fun shareVariantBoard(file: File) = share(file, "application/pdf")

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
        // Les liens actifs viennent du moteur : `state.bin` peut précéder les dernières actions.
        view.runOnEngine(redraw = false) { e ->
            val linked = e.layers().mapNotNull { e.sheetLink(it.id)?.sheetId }.toSet()
            scope.launch(Dispatchers.IO) {
                var failure: Throwable? = null
                try {
                    val meta = LibraryRepository(context.filesDir).readFeuilletMeta(feuillet.dir)
                    val out = context.contentResolver.openOutputStream(uri)
                        ?: throw JournalArchiveException(JournalArchiveException.Reason.IO, "Flux de sortie indisponible")
                    out.use {
                        JournalArchiveWriter.export(feuillet.dir, meta, width, height, it, sheetDependencies = { linked })
                    }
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

    fun exportPreflightInput(withPaper: Boolean = true): fr.pilmil.esquisse.export.ExportPreflightInput =
        fr.pilmil.esquisse.export.ExportPreflightInput.fromFeuillet(
            meta = feuillet.meta,
            nodes = nodes,
            canvasWidthPx = view.canvasWidthPx,
            canvasHeightPx = view.canvasHeightPx,
            withPaper = withPaper,
            paperColorArgb = paperArgb,
            paperGrain = paperGrain,
        )

    fun buildSheetTemplate(name: String): fr.pilmil.esquisse.library.SheetTemplate {
        val templateLayers = nodes.filterNot { it.isGroup }.map { node ->
            fr.pilmil.esquisse.library.SheetTemplateLayer(
                name = node.name,
                opacity = node.opacity,
                blendMode = node.blendMode,
                visible = node.visible,
            )
        }.ifEmpty {
            listOf(
                fr.pilmil.esquisse.library.SheetTemplateLayer(
                    name = context.getString(R.string.layer_default_name, 1),
                    opacity = 1f,
                    blendMode = EsquisseConstants.BLEND_NORMAL,
                    visible = true,
                ),
            )
        }
        return fr.pilmil.esquisse.library.SheetTemplate(
            id = java.util.UUID.randomUUID().toString(),
            name = fr.pilmil.esquisse.library.SheetTemplateStore.cleanName(name),
            widthPx = view.canvasWidthPx,
            heightPx = view.canvasHeightPx,
            physicalPaper = feuillet.meta.physicalPaper,
            paperColorArgb = paperArgb,
            paperTexture = paperTexture.code,
            paperGrain = paperGrain,
            layers = templateLayers,
            createdAtMs = System.currentTimeMillis(),
        )
    }

    private fun applyPendingTemplateLayersIfNeeded(e: EsquisseEngine) {
        val templateLayers = fr.pilmil.esquisse.library.SheetTemplateStore.readAndClearPendingLayers(feuillet.dir) ?: return
        val existing = e.layers()
        if (existing.size != 1) return
        val first = templateLayers.first()
        e.layerSetName(existing.first().id, first.name)
        e.layerSetProps(existing.first().id, first.opacity, first.blendMode, first.visible, false, false)
        for (index in 1 until templateLayers.size) {
            val spec = templateLayers[index]
            val newId = e.layerAdd(index)
            if (newId < 0) break
            e.layerSetName(newId, spec.name)
            e.layerSetProps(newId, spec.opacity, spec.blendMode, spec.visible, false, false)
        }
    }

    companion object {
        /** État laissé sur ce feuillet ; lu avant la création de la vue, donc avant celle du contrôleur. */
        fun restoreSession(
            sheetDir: File,
            presetIds: Set<Int>,
            customIds: Set<String>,
            extendedIds: Set<String>,
        ): SheetSession? = SheetSessionStore.read(sheetDir)?.withKnownBrushes(presetIds, customIds, extendedIds)

        /** Sans blocage : l'écriture se fait en arrière-plan et survit à la sortie de l'écran. */
        fun saveSession(sheetDir: File, session: SheetSession) {
            SheetSessionStore.save(sheetDir, session)
        }

        private const val THUMB_SIDE = 64
        private val IDENTITY_MATRIX = floatArrayOf(1f, 0f, 0f, 1f, 0f, 0f)
        private const val TIMELAPSE_SIDE = 720
        private const val TIMELAPSE_TARGET_SECONDS = 10
        private const val HEADLESS_BUDGET = 24L * 1024L * 1024L
        private const val MAX_RECEIPT_BYTES = 1024 * 1024
        private const val MAX_SVG_IMPORT_BYTES = 8L * 1024L * 1024L
    }
}
