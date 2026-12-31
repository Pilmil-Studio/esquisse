package fr.pilmil.esquisse.engine

import fr.pilmil.esquisse.BuildConfig
import fr.pilmil.esquisse.prefs.CalibrationMeasure

/**
 * Enveloppe JNI du moteur C++ Esquisse.
 * Toutes les méthodes (hors [memStatsGet]) doivent être appelées sur le thread GL, ou, pour un moteur
 * [headless] (rendu CPU jamais initialisé, lecture des tuiles seule), sur un unique thread de travail.
 */
class EsquisseEngine(
    budgetBytes: Long,
    override val canvasWidth: Int,
    override val canvasHeight: Int,
    dpPerPx: Float,
    headless: Boolean = false,
) : EngineBridge, SelectionEngine {
    @Volatile
    private var handle: Long = 0L

    @Volatile
    private var glThread: Thread? = null

    private val lifecycleLock = Any()

    init {
        handle = if (headless) {
            nativeCreateHeadless(budgetBytes, canvasWidth, canvasHeight, dpPerPx)
        } else {
            nativeCreate(budgetBytes, canvasWidth, canvasHeight, dpPerPx)
        }
    }

    val isCreated: Boolean
        get() = handle != 0L

    fun bindGlThread() {
        glThread = Thread.currentThread()
    }

    private fun assertGlThread() {
        if (!BuildConfig.DEBUG) return
        val expected = glThread ?: return
        val current = Thread.currentThread()
        check(current === expected) {
            "Appel EsquisseEngine sur mauvais thread (${current.name}, attendu ${expected.name})"
        }
    }

    override fun docOpen(dir: String): Int {
        assertGlThread()
        val h = handle
        liquifySessionCurrent = false
        return if (h != 0L) nativeDocOpen(h, dir) else EsquisseConstants.ES_ERR_STATE
    }

    override fun docCheckpoint(): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeDocCheckpoint(h) else EsquisseConstants.ES_ERR_STATE
    }

    override fun docClose(): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeDocClose(h) else EsquisseConstants.ES_ERR_STATE
    }

    override fun layerAdd(index: Int): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeLayerAdd(h, index) else EsquisseConstants.ES_ERR_STATE
    }

    override fun layerRemove(id: Int): Int {
        assertGlThread()
        val h = handle
        liquifySessionCurrent = false
        return if (h != 0L) nativeLayerRemove(h, id) else EsquisseConstants.ES_ERR_STATE
    }

    override fun layerSetActive(id: Int): Int {
        assertGlThread()
        val h = handle
        // Le même calque choisi de nouveau garde sa référence dans le moteur.
        if (id != selectedLayer) liquifySessionCurrent = false
        selectedLayer = id
        return if (h != 0L) nativeLayerSetActive(h, id) else EsquisseConstants.ES_ERR_STATE
    }

    fun generateGuidedFlats(referenceId: Int, marks: IntArray, gapPx: Int): Int =
        callInt { nativeGenerateGuidedFlats(it, referenceId, marks, gapPx) }

    private external fun nativeGenerateGuidedFlats(handle: Long, referenceId: Int, marks: IntArray, gapPx: Int): Int

    fun recolorFlat(id: Int, label: Int, from: Int, to: Int): Int =
        callInt { nativeRecolorFlat(it, id, label, from, to) }

    private external fun nativeRecolorFlat(handle: Long, id: Int, label: Int, from: Int, to: Int): Int

    fun addLinkedRaster(source: Int, index: Int): Int = callInt { nativeAddLinkedRaster(it, source, index) }
    fun linkedRasterSource(id: Int): Int = callInt { nativeLinkedRasterSource(it, id) }
    fun detachLinkedRaster(id: Int): Int = callInt { nativeDetachLinkedRaster(it, id) }
    fun addSheetLink(sheetId: String, layerId: Int, index: Int): Int =
        callInt { nativeAddSheetLink(it, sheetId, layerId, index) }

    /** Lien du calque [id] vers un autre feuillet, ou null. */
    fun sheetLink(id: Int): SheetLink? {
        assertGlThread()
        val h = handle
        if (h == 0L) return null
        val out = IntArray(2)
        val sheetId = nativeSheetLink(h, id, out) ?: return null
        return SheetLink(sheetId, out[0], out[1] != 0)
    }

    private external fun nativeAddLinkedRaster(handle: Long, source: Int, index: Int): Int
    private external fun nativeLinkedRasterSource(handle: Long, id: Int): Int
    private external fun nativeDetachLinkedRaster(handle: Long, id: Int): Int
    private external fun nativeAddSheetLink(handle: Long, sheetId: String, layerId: Int, index: Int): Int
    private external fun nativeSheetLink(handle: Long, id: Int, out: IntArray): String?

    fun getRasterAffine(id: Int, matrix: FloatArray): Int = callInt { nativeLayerGetRasterAffine(it, id, matrix) }

    fun setRasterAffine(id: Int, matrix: FloatArray): Int = callInt { nativeLayerSetRasterAffine(it, id, matrix) }

    private external fun nativeLayerGetRasterAffine(handle: Long, id: Int, matrix: FloatArray): Int
    private external fun nativeLayerSetRasterAffine(handle: Long, id: Int, matrix: FloatArray): Int

    fun layerSetVisibility(visibility: Map<Int, Boolean>): Int {
        val entries = visibility.entries.toList()
        return callInt { handle ->
            nativeLayerSetVisibility(
                handle, IntArray(entries.size) { entries[it].key },
                ByteArray(entries.size) { if (entries[it].value) 1 else 0 },
            )
        }
    }

    private external fun nativeLayerSetVisibility(handle: Long, ids: IntArray, flags: ByteArray): Int

    override fun layerSetProps(
        id: Int,
        opacity: Float,
        blendMode: Int,
        visible: Boolean,
        alphaLock: Boolean,
        clip: Boolean,
    ): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) {
            nativeLayerSetProps(h, id, opacity, blendMode, visible, alphaLock, clip)
        } else {
            EsquisseConstants.ES_ERR_STATE
        }
    }

    override fun strokeBegin(
        brush: Int,
        baseRadius: Float,
        colorArgb: Int,
        opacity: Float,
        seed: Long,
        viewScreenToCanvas: FloatArray,
        sx: Float,
        sy: Float,
        tMs: Double,
        pressure: Float,
        touchMajor: Float,
        tilt: Float,
        orientation: Float,
    ): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) {
            nativeStrokeBegin(
                h,
                brush,
                baseRadius,
                colorArgb,
                opacity,
                seed,
                viewScreenToCanvas,
                sx,
                sy,
                tMs,
                pressure,
                touchMajor,
                tilt,
                orientation,
            )
        } else {
            EsquisseConstants.ES_ERR_STATE
        }
    }

    override fun strokeBeginCustom(
        brush: Int,
        baseRadius: Float,
        colorArgb: Int,
        opacity: Float,
        seed: Long,
        viewScreenToCanvas: FloatArray,
        sx: Float,
        sy: Float,
        tMs: Double,
        pressure: Float,
        touchMajor: Float,
        tilt: Float,
        orientation: Float,
        overrides: BrushOverrides,
    ): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) {
            nativeStrokeBeginCustom(
                h,
                brush,
                baseRadius,
                colorArgb,
                opacity,
                seed,
                viewScreenToCanvas,
                sx,
                sy,
                tMs,
                pressure,
                touchMajor,
                tilt,
                orientation,
                overrides.grainStrength,
                overrides.hardness,
                overrides.speedSensitivity,
                overrides.startStyle,
                overrides.endStyle,
                overrides.scatter,
                overrides.tiltResponse,
                overrides.fixedAspect,
                overrides.tipShape,
                overrides.wetPickup,
            )
        } else {
            EsquisseConstants.ES_ERR_STATE
        }
    }

    override fun strokeAdd(buffer: RawSampleBuffer): Int {
        assertGlThread()
        val h = handle
        if (h == 0L) return EsquisseConstants.ES_ERR_STATE
        if (buffer.count <= 0) return EsquisseConstants.ES_OK
        return nativeStrokeAdd(h, buffer.floats, buffer.timestamps, buffer.count)
    }

    override fun strokeCancel(): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeStrokeCancel(h) else EsquisseConstants.ES_ERR_STATE
    }

    override fun strokeEnd(): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeStrokeEnd(h) else EsquisseConstants.ES_ERR_STATE
    }

    override fun undo(): Int {
        assertGlThread()
        val h = handle
        liquifySessionCurrent = false
        return if (h != 0L) nativeUndo(h) else EsquisseConstants.ES_ERR_STATE
    }

    override fun redo(): Int {
        assertGlThread()
        val h = handle
        liquifySessionCurrent = false
        return if (h != 0L) nativeRedo(h) else EsquisseConstants.ES_ERR_STATE
    }

    /** Masque [EsquisseConstants.HISTORY_CAN_UNDO] / [EsquisseConstants.HISTORY_CAN_REDO], négatif si erreur. */
    override fun historyState(): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeHistoryState(h) else EsquisseConstants.ES_ERR_STATE
    }

    /** Étape que [undo] retirerait, propre à chaque étape ; 0 si rien à annuler. */
    fun historyTopId(): Long {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeHistoryTopId(h) else 0L
    }

    fun glInit(): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeGlInit(h) else EsquisseConstants.ES_ERR_STATE
    }

    fun glRelease() {
        assertGlThread()
        val h = handle
        if (h != 0L) {
            nativeGlRelease(h)
        }
    }

    override fun renderFront(viewCanvasToScreen: FloatArray, predicted: RawSampleBuffer?, tipOut: FloatArray?): Boolean {
        assertGlThread()
        val h = handle
        if (h == 0L) return false
        return if (predicted != null && predicted.count > 0) {
            nativeRenderFront(
                h,
                viewCanvasToScreen,
                predicted.floats,
                predicted.timestamps,
                predicted.count,
                tipOut,
            )
        } else {
            nativeRenderFront(h, viewCanvasToScreen, null, null, 0, tipOut)
        }
    }

    override fun renderFull(viewCanvasToScreen: FloatArray) {
        assertGlThread()
        val h = handle
        if (h != 0L) {
            nativeRenderFull(h, viewCanvasToScreen)
        }
    }

    override fun trim(level: Int) {
        assertGlThread()
        val h = handle
        if (level >= EsquisseConstants.TRIM_RUNNING_CRITICAL) liquifySessionCurrent = false
        if (h != 0L) {
            nativeTrim(h, level)
        }
    }

    /** Lecture thread-safe des compteurs atomiques de mémoire (§3). */
    fun memStatsGet(outStats: LongArray) {
        require(outStats.size >= EsquisseConstants.MEM_STATS_COUNT)
        synchronized(lifecycleLock) {
            val h = handle
            if (h != 0L) {
                nativeMemStatsGet(h, outStats)
            }
        }
    }

    // ---- API v2 ----

    private inline fun callInt(block: (Long) -> Int): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) block(h) else EsquisseConstants.ES_ERR_STATE
    }

    // Tampons réutilisés (thread du moteur uniquement) : aucune allocation par appel de la pipette ou des miniatures.
    private val layerInts = IntArray(6)
    private val layerFloat = FloatArray(1)
    private val dims = IntArray(2)

    override fun layerCount(): Int = callInt { nativeLayerCount(it) }

    override fun layerGet(index: Int): EngineLayer? {
        assertGlThread()
        val h = handle
        if (h == 0L) return null
        val name = nativeLayerGet(h, index, layerInts, layerFloat) ?: return null
        return EngineLayer(
            id = layerInts[0],
            name = name,
            opacity = layerFloat[0],
            blendMode = layerInts[1],
            visible = layerInts[2] != 0,
            alphaLock = layerInts[3] != 0,
            clip = layerInts[4] != 0,
            hasMask = layerInts[5] > 0,
        )
    }

    /** Liste complète, du calque du bas au calque du haut. */
    override fun layers(): List<EngineLayer> {
        val n = layerCount()
        if (n <= 0) return emptyList()
        return (0 until n).mapNotNull { layerGet(it) }
    }

    fun layerSetMask(id: Int, fromSelection: Boolean): Int =
        callInt { nativeLayerSetMask(it, id, if (fromSelection) 1 else 0) }

    // ---- v7 : limites de l'appareil et groupes (évolution 19) ----

    private val nodeInts = IntArray(NODE_INT_COUNT)
    private val nodeFloat = FloatArray(1)

    /** Limites de création ; l'ouverture d'un document qui les dépasse reste permise. */
    fun setLimits(maxGroupDepth: Int, maxLayers: Int): Int = callInt { nativeSetLimits(it, maxGroupDepth, maxLayers) }

    /** Nombre de nœuds (calques et groupes), négatif si erreur. */
    override fun nodeCount(): Int = callInt { nativeNodeCount(it) }

    override fun nodeGet(index: Int): EngineNode? {
        assertGlThread()
        val h = handle
        if (h == 0L) return null
        val name = nativeNodeGet(h, index, nodeInts, nodeFloat) ?: return null
        return EngineNode(
            id = nodeInts[0],
            name = name,
            isGroup = nodeInts[1] == EsquisseConstants.NODE_GROUP,
            parentId = nodeInts[2],
            depth = nodeInts[3],
            expanded = nodeInts[4] != 0,
            opacity = nodeFloat[0],
            blendMode = nodeInts[5],
            visible = nodeInts[6] != 0,
            alphaLock = nodeInts[7] != 0,
            clip = nodeInts[8] != 0,
            hasMask = nodeInts[9] != 0,
            maskEnabled = nodeInts[10] != 0,
            maskDefault = nodeInts[11],
            isVector = nodeInts[1] == EsquisseConstants.NODE_VECTOR,
            relief = nativeLayerGetRelief(h, nodeInts[0]) == 1,
        )
    }

    /** Arbre complet en ordre plat, du nœud le plus bas au plus haut. */
    override fun nodes(): List<EngineNode> {
        val n = nodeCount()
        if (n <= 0) return emptyList()
        return (0 until n).mapNotNull { nodeGet(it) }
    }

    /** Groupe vide (Transmettre) au rang [indexInParent] (depuis le bas, -1 = au-dessus) ; renvoie son id. */
    fun groupAdd(parentId: Int, indexInParent: Int): Int = callInt { nativeGroupAdd(it, parentId, indexInParent) }

    /** Range des nœuds de même parent dans un nouveau groupe ; renvoie son id. */
    fun groupWrap(ids: IntArray): Int = callInt { nativeGroupWrap(it, ids) }

    /** [indexInParent] : rang parmi les enfants, compté sans le nœud déplacé (-1 = au-dessus). */
    fun layerReparent(id: Int, newParentId: Int, indexInParent: Int): Int =
        callInt { nativeLayerReparent(it, id, newParentId, indexInParent) }

    fun groupUngroup(id: Int): Int = callInt { nativeGroupUngroup(it, id) }
    fun groupRemove(id: Int): Int = callInt { nativeGroupRemove(it, id) }

    /** Renvoie l'id du calque qui remplace le groupe. */
    fun groupFlatten(id: Int): Int = callInt { nativeGroupFlatten(it, id) }

    fun groupSetExpanded(id: Int, expanded: Boolean): Int =
        callInt { nativeGroupSetExpanded(it, id, if (expanded) 1 else 0) }

    // ---- v7 : masques de fusion 8 bits et cible d'édition (évolution 19, §4) ----

    /** Ajoute un masque (calque ou groupe) ; [mode] : `MASK_*`. `ES_ERR_STATE` s'il existe déjà. */
    fun maskAdd(nodeId: Int, mode: Int): Int = callInt { nativeMaskAdd(it, nodeId, mode) }

    /** [apply] : cuit le masque dans les pixels (calque seulement) ; sinon le jette. */
    fun maskRemove(nodeId: Int, apply: Boolean): Int = callInt { nativeMaskRemove(it, nodeId, if (apply) 1 else 0) }

    fun maskInvert(nodeId: Int): Int = callInt { nativeMaskInvert(it, nodeId) }

    fun maskSetEnabled(nodeId: Int, enabled: Boolean): Int =
        callInt { nativeMaskSetEnabled(it, nodeId, if (enabled) 1 else 0) }

    /**
     * Miniature du masque en niveaux de gris (1 octet par pixel, 255 = révélé) dans [out], qui doit contenir au moins
     * `maxSide * maxSide` octets ; renvoie (largeur, hauteur) ou null en cas d'erreur (dont l'absence de masque).
     */
    fun maskThumbnail(nodeId: Int, maxSide: Int, out: ByteArray): Pair<Int, Int>? {
        val rc = callInt { nativeMaskThumbnail(it, nodeId, maxSide, out, dims) }
        return if (rc == EsquisseConstants.ES_OK) dims[0] to dims[1] else null
    }

    /** [target] : `TARGET_*`. `ES_ERR_STATE` sans masque sur le porteur ou pendant un trait. */
    fun editTargetSet(target: Int): Int = callInt { nativeEditTargetSet(it, target) }

    /** Cible courante (`TARGET_*`) ; elle revient aux pixels quand le calque actif change ou que le masque disparaît. */
    fun editTargetGet(): Int = callInt { nativeEditTargetGet(it) }

    /** Nœud, calque ou groupe, dont le masque reçoit les traits en cible Masque (sans appel : le calque actif). */
    fun editTargetSetNode(nodeId: Int): Int = callInt { nativeEditTargetSetNode(it, nodeId) }

    fun layerMove(id: Int, newIndex: Int): Int = callInt { nativeLayerMove(it, id, newIndex) }

    /**
     * Aperçu d'opacité, sans journal ni étape d'annulation. Il cesse avec [layerClearOpacityPreview] ou avec
     * [layerSetProps] sur le même calque. `ES_ERR_STATE` pendant un trait.
     */
    fun layerSetOpacityPreview(id: Int, opacity: Float): Int =
        callInt { nativeLayerSetOpacityPreview(it, id, opacity.coerceIn(0f, 1f)) }

    fun layerClearOpacityPreview(): Int =
        callInt { nativeLayerSetOpacityPreview(it, 0, EngineExtras.OPACITY_PREVIEW_CLEAR) }

    fun layerSetName(id: Int, name: String): Int = callInt { nativeLayerSetName(it, id, name) }

    /** Miniature RGBA8 du calque dans [out] ; renvoie (largeur, hauteur) ou null en cas d'erreur. */
    fun layerThumbnail(id: Int, maxSide: Int, out: ByteArray): Pair<Int, Int>? {
        val rc = callInt { nativeLayerThumbnail(it, id, maxSide, out, dims) }
        return if (rc == EsquisseConstants.ES_OK) dims[0] to dims[1] else null
    }

    override fun setSymmetry(mode: Int, cx: Float, cy: Float, radialCount: Int): Int =
        callInt { nativeSetSymmetry(it, mode, cx, cy, radialCount) }

    /** Variation des branches reflétées (0 = copies exactes). */
    fun setSymmetryOrganic(amount: Float): Int = callInt { nativeSetSymmetryOrganic(it, amount) }

    override fun setInputOptions(stringPullDp: Float, quickShape: Boolean): Int =
        callInt { nativeSetInputOptions(it, stringPullDp, if (quickShape) 1 else 0) }

    /**
     * Mode ombrage : au doigt, inclinaison virtuelle [tiltRad] (radians, 0 < tiltRad <= pi/2) et azimut simulé le long du
     * trait ; les brosses sensibles à l'inclinaison couchent alors la mine.
     */
    override fun setShading(on: Boolean, tiltRad: Float): Int =
        callInt { nativeSetShading(it, if (on) 1 else 0, tiltRad) }

    /** Lissage des tremblements : un seul curseur [0, 1] (filtre, suppression des tremblements, corde tirée). */
    fun setStabilization(amount: Float): Int = callInt { nativeSetStabilization(it, amount) }

    /** Plage de vitesse (dp/ms) de la pression simulée au doigt ; (0, 0) = valeurs par défaut. */
    fun setSimSpeed(minDpPerMs: Float, rangeDpPerMs: Float): Int =
        callInt { nativeSetSimSpeed(it, minDpPerMs, rangeDpPerMs) }

    /**
     * Budgets du travail de fond (évolution 17, phase 1). À appeler avant [glInit] : ES_ERR_STATE sinon.
     * Les bornes sont ramenées dans l'intervalle par le moteur.
     */
    fun setPerfProfile(p: PerfProfile): Int = callInt {
        nativeSetPerfProfile(
            it, p.pboRing, p.readbackPerFrame, p.readbackHighWater, p.undoRamBytes, p.workerBuffers, p.gpuUndoTiles,
        )
    }

    /** Second doigt posé pendant le maintien d'une forme QuickShape : contraint la forme (15°, cercle, carré, équilatéral). */
    fun strokeConstrain(constrained: Boolean): Int = callInt { nativeStrokeConstrain(it, if (constrained) 1 else 0) }

    /** 0 = aucune forme QuickShape active, 1 = forme reconnue (le retour haptique ne part que dans ce cas). */
    fun strokeShapeState(): Int = callInt { nativeStrokeShapeState(it) }

    override fun setPresentOptions(
        paperArgb: Int,
        paperGrain: Float,
        grayscale: Boolean,
        grid: Int,
        gridSpacing: Float,
        gridColorArgb: Int,
        negative: Boolean,
    ): Int = callInt {
        val flags = PresentFlags.of(grayscale, negative)
        nativeSetPresentOptions(it, paperArgb, paperGrain, flags, grid, gridSpacing, gridColorArgb)
    }

    /** Aimantation des traits à la grille ; à renvoyer après chaque ouverture de document. */
    fun setGridSnap(snap: GridSnap): Int =
        callInt { nativeSetGridSnap(it, if (snap.isActive) 1 else 0, snap.gridType, snap.spacingPx) }

    /** Papier du fichier ORA d'où vient le document ouvert ; `null` s'il n'en portait pas. */
    fun docImportedPaper(): ImportedPaper? {
        val ints = IntArray(2)
        val floats = FloatArray(1)
        val grainId = ByteArray(EngineExtras.PAPER_GRAIN_ID_BYTES)
        val rc = callInt { nativeDocImportedPaper(it, ints, floats, grainId) }
        if (rc != EsquisseConstants.ES_OK || ints[0] == 0) return null
        return ImportedPaper(argb = ints[1], strength = floats[0], grainId = cString(grainId))
    }

    /** Couleur affichée en un point de toile (0xAARRGGBB, entre 0 et 2^32-1), ou un code d'erreur négatif. */
    override fun pickColor(cx: Float, cy: Float): Long {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativePickColor(h, cx, cy) else EsquisseConstants.ES_ERR_STATE.toLong()
    }

    fun pickColorLayer(cx: Float, cy: Float, layerId: Int = -1): Long {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativePickColorLayer(h, cx, cy, layerId) else EsquisseConstants.ES_ERR_STATE.toLong()
    }

    fun readCompositePatch(x: Int, y: Int, w: Int, h: Int, out: ByteArray): Int =
        callInt { nativeReadCompositePatch(it, x, y, w, h, out) }

    /** Débordement des prochains remplissages sous le bord du trait (0 = aucun). */
    fun setFillUnder(px: Int): Int = callInt { nativeSetFillUnder(it, px) }

    /** `ES_ERR_MEMORY` quand le budget de hauteurs est atteint. */
    fun setLayerRelief(id: Int, enabled: Boolean): Int = callInt { nativeLayerSetRelief(it, id, enabled) }

    override fun fill(cx: Float, cy: Float, argb: Int, tolerance: Float, gapPx: Int, referenceAll: Boolean): Int =
        callInt { nativeFill(it, cx, cy, argb, tolerance, gapPx, if (referenceAll) 1 else 0) }

    /** [rgba] : tampon direct RGBA8 non prémultiplié (w × h × 4 octets). Renvoie l'id du calque ou une erreur. */
    fun importImage(rgba: java.nio.ByteBuffer, w: Int, h: Int, mode: Int): Int =
        callInt { nativeImportImage(it, rgba, w, h, mode) }

    // ---- API v3 : sélection et transformation (coordonnées en pixels de toile) ----

    /** [xy] : x0, y0, x1, y1... ; [mode] : [EsquisseConstants.SELECTION_REPLACE], `_ADD` ou `_SUBTRACT`. */
    override fun selectionLasso(xy: FloatArray, nPoints: Int, mode: Int): Int =
        callInt { nativeSelectionLasso(it, xy, nPoints, mode) }

    override fun selectionMagicWand(
        cx: Float,
        cy: Float,
        tolerance: Float,
        gapPx: Int,
        referenceAll: Boolean,
        mode: Int,
    ): Int = callInt {
        nativeSelectionMagicWand(it, cx, cy, tolerance, gapPx, if (referenceAll) 1 else 0, mode)
    }

    override fun selectionFromLayerAlpha(layerId: Int, mode: Int): Int = callInt {
        nativeSelectionFromLayerAlpha(it, layerId, mode)
    }

    override fun selectionFeather(radiusPx: Float): Int =
        callInt { nativeSelectionFeather(it, radiusPx) }

    /** Voile hors sélection dessiné par le moteur (contour progressif et maillage compris) ; 0 = sans voile. */
    fun selectionSetVeil(alpha: Float): Int = callInt { nativeSelectionSetVeil(it, alpha) }

    override fun selectionAll(): Int = callInt { nativeSelectionAll(it) }
    override fun selectionInvert(): Int = callInt { nativeSelectionInvert(it) }
    fun saveNamedSelection(): ByteArray? {
        assertGlThread()
        val h = handle
        return if (h == 0L) null else nativeSaveNamedSelection(h)
    }
    fun restoreNamedSelection(bytes: ByteArray): Int = callInt { nativeRestoreNamedSelection(it, bytes) }

    private external fun nativeSaveNamedSelection(handle: Long): ByteArray?
    private external fun nativeRestoreNamedSelection(handle: Long, bytes: ByteArray): Int

    override fun selectionClear(): Int = callInt { nativeSelectionClear(it) }

    /** Remplit [out] (x, y, largeur, hauteur) et renvoie true si la sélection est non vide. */
    override fun selectionBounds(out: FloatArray): Boolean {
        require(out.size >= 4)
        return callInt { nativeSelectionBounds(it, out) } == 1
    }

    override fun selectionErase(): Int = callInt { nativeSelectionErase(it) }

    /** Renvoie l'id du nouveau calque (non activé) ou un code d'erreur négatif. */
    fun selectionToNewLayer(cut: Boolean): Int = callInt { nativeSelectionToNewLayer(it, if (cut) 1 else 0) }

    fun transformBegin(): Int = callInt { nativeTransformBegin(it) }

    /** [m] = {a, b, c, d, tx, ty}, relative à l'état de [transformBegin]. */
    fun transformUpdate(m: FloatArray): Int {
        require(m.size >= 6)
        return callInt { nativeTransformUpdate(it, m) }
    }

    fun transformUpdateMesh(xy18: FloatArray): Int {
        require(xy18.size >= 18)
        return callInt { nativeTransformUpdateMesh(it, xy18) }
    }

    /** Garde l'état du calque actif comme référence de [LiquifyMode.RECONSTRUCT] ; `ES_ERR_MEMORY` s'il est trop lourd. */
    fun liquifyBeginSession(): Int {
        val rc = callInt { nativeLiquifyBeginSession(it) }
        // Un refus (calque trop lourd) vaut pour tout le calque : ne pas le relire à chaque trait.
        liquifySessionCurrent = true
        return rc
    }

    fun liquifyEndSession(): Int {
        liquifySessionCurrent = false
        return callInt { nativeLiquifyEndSession(it) }
    }

    /**
     * Faux quand la session est à (re)prendre : le moteur l'oublie en changeant de calque actif, en annulant, en
     * rétablissant, en modifiant la toile et sous mémoire critique, sans le signaler.
     */
    var liquifySessionCurrent = false
        private set
    private var selectedLayer = -1

    /** [mode] : code d'un [LiquifyMode] ; [pressure] : une valeur par point, `null` = 1 partout. */
    fun liquifyStroke(
        mode: Int,
        radiusPx: Float,
        strength: Float,
        xy: FloatArray,
        nPoints: Int,
        pressure: FloatArray? = null,
    ): Int = callInt { nativeLiquifyStroke(it, mode, radiusPx, strength, xy, pressure, nPoints) }

    /** Aperçu du geste en cours, sans écriture ni historique ; [xy] tient tout le geste depuis son début. */
    fun liquifyPreview(
        mode: Int,
        radiusPx: Float,
        strength: Float,
        xy: FloatArray,
        nPoints: Int,
        pressure: FloatArray?,
    ): Int = callInt { nativeLiquifyPreview(it, mode, radiusPx, strength, xy, pressure, nPoints) }

    fun liquifyPreviewCancel(): Int = callInt { nativeLiquifyPreviewCancel(it) }

    fun transformCommit(): Int = callInt { nativeTransformCommit(it) }
    fun transformCancel(): Int = callInt { nativeTransformCancel(it) }
    fun transformActive(): Boolean = callInt { nativeTransformActive(it) } == 1

    fun exportOra(path: String): Int = callInt { nativeExportOra(it, path) }
    fun exportPsd(path: String): Int = callInt { nativeExportPsd(it, path) }
    fun exportPngRegionScaled(
        path: String, left: Int, top: Int, right: Int, bottom: Int, width: Int, height: Int,
    ): Int = callInt { nativeExportPngRegionScaled(it, path, left, top, right, bottom, width, height) }

    private external fun nativeExportPngRegionScaled(
        handle: Long, path: String, left: Int, top: Int, right: Int, bottom: Int, width: Int, height: Int,
    ): Int

    fun exportPngRegion(path: String, left: Int, top: Int, right: Int, bottom: Int): Int =
        callInt { nativeExportPngRegion(it, path, left, top, right, bottom) }

    fun exportPng(path: String, withPaper: Boolean): Int =
        callInt { nativeExportPng(it, path, if (withPaper) 1 else 0) }

    fun exportSvg(path: String, flags: Int): Int =
        callInt { nativeExportSvg(it, path, flags) }

    /** Fusion d'une copie extraite dans [peerDir] ; [counts] : ajoutés, versions, conflits, retraits, non repris. */
    fun mergePeer(peerDir: String, label: String, counts: IntArray): Int =
        callInt { nativeMergePeer(it, peerDir, label, counts) }

    fun importSvgLayer(path: String): Int =
        callInt { nativeImportSvgLayer(it, path) }

    fun vectorLayerAdd(parentId: Int, indexInParent: Int): Int =
        callInt { nativeVectorLayerAdd(it, parentId, indexInParent) }

    fun vectorPathCount(layerId: Int): Int =
        callInt { nativeVectorPathCount(it, layerId) }

    fun vectorPathGet(layerId: Int, pathIndex: Int): VectorPathData? {
        assertGlThread()
        val h = handle
        if (h == 0L) return null
        val hi = IntArray(VECTOR_HEADER_INT_COUNT)
        val hf = FloatArray(VECTOR_HEADER_FLOAT_COUNT)
        val nodeCount = nativeVectorPathGet(h, layerId, pathIndex, hi, hf, null)
        if (nodeCount < 0) return null
        val packed = if (nodeCount > 0) FloatArray(nodeCount * VECTOR_NODE_FLOAT_STRIDE) else null
        if (packed != null) {
            val got = nativeVectorPathGet(h, layerId, pathIndex, hi, hf, packed)
            if (got < 0) return null
        }
        val nodes = if (packed != null) {
            List(nodeCount) { i ->
                val b = i * VECTOR_NODE_FLOAT_STRIDE
                VectorNodeData(
                    x = packed[b],
                    y = packed[b + 1],
                    inX = packed[b + 2],
                    inY = packed[b + 3],
                    outX = packed[b + 4],
                    outY = packed[b + 5],
                    width = packed[b + 6],
                )
            }
        } else {
            emptyList()
        }
        return VectorPathData(
            id = hi[0],
            strokeArgb = hi[1],
            fillArgb = hi[2],
            strokeWidth = hf[0],
            opacity = hf[1],
            cap = hi[3],
            join = hi[4],
            closed = hi[5] != 0,
            variableWidth = hi[6] != 0,
            nodes = nodes,
        )
    }

    fun vectorPathHit(layerId: Int, cx: Float, cy: Float, tolerancePx: Float): Int =
        callInt { nativeVectorPathHit(it, layerId, cx, cy, tolerancePx) }

    fun vectorPathAdd(layerId: Int, path: VectorPathData): Int = callInt { h ->
        val packed = packVectorNodes(path.nodes)
        nativeVectorPathAdd(h, layerId, vectorHeaderInts(path), vectorHeaderFloats(path), packed, path.nodes.size)
    }

    fun vectorPathUpdate(layerId: Int, pathIndex: Int, path: VectorPathData): Int = callInt { h ->
        val packed = packVectorNodes(path.nodes)
        nativeVectorPathUpdate(
            h, layerId, pathIndex, vectorHeaderInts(path), vectorHeaderFloats(path), packed, path.nodes.size,
        )
    }

    fun vectorPathRemove(layerId: Int, pathIndex: Int): Int =
        callInt { nativeVectorPathRemove(it, layerId, pathIndex) }

    fun vectorPathTranslate(layerId: Int, pathIndex: Int, dx: Float, dy: Float): Int =
        callInt { nativeVectorPathTranslate(it, layerId, pathIndex, dx, dy) }

    fun vectorLayerRasterize(layerId: Int): Int =
        callInt { nativeVectorLayerRasterize(it, layerId) }

    fun vectorEraserSkipped(): Int = callInt { nativeVectorEraserSkipped(it) }

    fun vectorEraseIntersection(layerId: Int, cx: Float, cy: Float, tolerancePx: Float): Int =
        callInt { nativeVectorEraseIntersection(it, layerId, cx, cy, tolerancePx) }

    fun shadingPass(sourceId: Int, lightX: Float, lightY: Float, distancePx: Int, argb: Int): Int =
        callInt { nativeShadingPass(it, sourceId, lightX, lightY, distancePx, argb) }

    private fun vectorHeaderInts(p: VectorPathData): IntArray = intArrayOf(
        p.id, p.strokeArgb, p.fillArgb, p.cap, p.join, if (p.closed) 1 else 0, if (p.variableWidth) 1 else 0,
    )

    private fun vectorHeaderFloats(p: VectorPathData): FloatArray = floatArrayOf(p.strokeWidth, p.opacity)

    private fun packVectorNodes(nodes: List<VectorNodeData>): FloatArray {
        val out = FloatArray(nodes.size * VECTOR_NODE_FLOAT_STRIDE)
        nodes.forEachIndexed { i, n ->
            val b = i * VECTOR_NODE_FLOAT_STRIDE
            out[b] = n.x
            out[b + 1] = n.y
            out[b + 2] = n.inX
            out[b + 3] = n.inY
            out[b + 4] = n.outX
            out[b + 5] = n.outY
            out[b + 6] = n.width
        }
        return out
    }
    fun exportJpg(path: String, quality: Int): Int = callInt { nativeExportJpg(it, path, quality) }

    fun exportBand(scale: Float, y0: Int, rows: Int, out: ByteArray): Int =
        callInt { nativeExportBand(it, scale, y0, rows, out, out.size) }

    fun renderThumbnail(maxSide: Int, out: ByteArray): Pair<Int, Int>? {
        val rc = callInt { nativeRenderThumbnail(it, maxSide, out, dims, 0, -1) }
        return if (rc == EsquisseConstants.ES_OK) dims[0] to dims[1] else null
    }

    /**
     * Une tranche de la miniature en direct : 1 à poursuivre, ES_OK quand [out] (maxSide² × 4) est écrit et
     * [lastWidth] / [lastHeight] à jour, négatif si le moteur ne peut pas sans attendre.
     */
    fun thumbnailStep(maxSide: Int, restart: Boolean, budgetUs: Int, out: ByteArray): Int =
        callInt { nativeThumbnailStep(it, maxSide, restart, budgetUs, out, dims) }

    fun renderAnimationFrame(frameId: Int, bgLayerId: Int, maxSide: Int, out: ByteArray): Pair<Int, Int>? {
        val rc = callInt { nativeRenderThumbnail(it, maxSide, out, dims, frameId, bgLayerId) }
        return if (rc == EsquisseConstants.ES_OK) dims[0] to dims[1] else null
    }

    fun historyCount(): Int = callInt { nativeHistoryCount(it) }
    fun historyFork(step: Int, destDir: String): Int = callInt { nativeHistoryFork(it, step, destDir) }

    /** Variante où le trait de l'étape [step] a changé ; [argb] 0 et [baseRadius] 0 : inchangés. */
    fun historyRestyleFork(step: Int, argb: Int, baseRadius: Float, destDir: String): Int =
        callInt { nativeHistoryRestyleFork(it, step, argb, baseRadius, -1f, destDir) }

    fun historyMarkers(): List<HistoryMarker> {
        assertGlThread()
        val h = handle
        if (h == 0L) return emptyList()
        val raw = nativeHistoryMarkers(h)
        val out = ArrayList<HistoryMarker>(raw.size / 3)
        var i = 0
        while (i + 2 < raw.size) {
            out += HistoryMarker(step = raw[i], kind = raw[i + 1], layerId = raw[i + 2])
            i += 3
        }
        return out
    }

    fun historyForkLayer(step: Int, layerId: Int): Int = callInt { nativeHistoryForkLayer(it, step, layerId) }
    fun historyStrokeAt(x: Float, y: Float, tolerance: Float): Int = callInt { nativeHistoryStrokeAt(it, x, y, tolerance) }

    fun historyCanSelectiveUndo(step: Int): Boolean = callInt { nativeHistoryCanSelectiveUndo(it, step) } == 1
    fun historySelectiveUndo(step: Int): Int = callInt { nativeHistorySelectiveUndo(it, step) }

    /** Calque que le retrait de l'étape modifierait, 0 si elle ne peut pas être retirée. */
    fun historyStepLayer(step: Int): Int = callInt { nativeHistoryStepLayer(it, step) }

    /** Atténue (keep > 0) ou retire (keep = 0) le trait de l'étape. */
    fun historySelectiveFade(step: Int, keep: Float): Int = callInt { nativeHistorySelectiveFade(it, step, keep) }

    /** Code moteur et, si ES_OK, taille de la vignette du document après [historySelectiveFade]. */
    fun historySelectivePreview(step: Int, keep: Float, maxSide: Int, out: ByteArray): Pair<Int, Pair<Int, Int>?> {
        val rc = callInt { nativeHistorySelectivePreview(it, step, keep, maxSide, out, dims) }
        return rc to if (rc == EsquisseConstants.ES_OK) dims[0] to dims[1] else null
    }

    fun historyPreview(step: Int, maxSide: Int, out: ByteArray): Pair<Int, Int>? {
        val rc = callInt { nativeHistoryPreview(it, step, maxSide, out, dims) }
        return if (rc == EsquisseConstants.ES_OK) dims[0] to dims[1] else null
    }

    /** Libère le moteur d'aperçu persistant de la frise (à appeler quand elle se ferme). */
    fun historyPreviewEnd() {
        assertGlThread()
        val h = handle
        if (h != 0L) nativeHistoryPreviewEnd(h)
    }

    fun timelapseOpen(maxSide: Int, strokesPerFrame: Int): Int =
        callInt { nativeTimelapseOpen(it, maxSide, strokesPerFrame) }

    fun timelapseOpenRange(maxSide: Int, strokesPerFrame: Int, startStep: Int, endStep: Int): Int =
        callInt { nativeTimelapseOpenRange(it, maxSide, strokesPerFrame, startStep, endStep) }

    /** Calques masqués dans les prochains timelapse (rendu MP4 seulement). */
    fun timelapseSetHiddenLayers(ids: IntArray): Int = callInt { nativeTimelapseSetHiddenLayers(it, ids) }

    fun setAnimationOptions(
        enabled: Boolean,
        activeFrameLayer: Int,
        prevFrameLayer: Int,
        nextFrameLayer: Int,
        prevAlpha: Float = 0.30f,
        nextAlpha: Float = 0.15f,
        bgLayerId: Int = -1,
    ): Int = callInt {
        nativeSetAnimationOptions(
            it,
            if (enabled) 1 else 0,
            activeFrameLayer,
            prevFrameLayer,
            nextFrameLayer,
            prevAlpha,
            nextAlpha,
            bgLayerId,
        )
    }

    fun exportAnimationGif(
        path: String,
        maxSide: Int,
        frameLayerIds: IntArray,
        frameHolds: IntArray,
        bgLayerId: Int,
        fps: Int,
    ): Int = callInt { nativeExportAnimationGif(it, path, maxSide, frameLayerIds, frameHolds, bgLayerId, fps) }

    fun layerSetGroupHidden(ids: IntArray): Int = callInt { nativeLayerSetGroupHidden(it, ids) }

    fun layerCopyGroup(ids: IntArray, name: String, opacity: Float, blendMode: Int): Int =
        callInt { nativeLayerCopyGroup(it, ids, name, opacity, blendMode) }

    fun layerDuplicate(id: Int): Int = callInt { nativeLayerDuplicate(it, id) }

    /** À appeler avant docOpen : la relecture du journal nomme les copies avec ce suffixe. */
    fun setCopySuffix(suffix: String): Int = callInt { nativeSetCopySuffix(it, suffix) }

    fun layerMergeDown(id: Int): Int = callInt { nativeLayerMergeDown(it, id) }
    fun layerClear(id: Int): Int = callInt { nativeLayerClear(it, id) }
    fun layerFlip(id: Int, horizontal: Boolean): Int =
        callInt { nativeLayerFlip(it, id, if (horizontal) 1 else 0) }

    /** Aperçu non destructif sur le calque actif ; `null` le termine et rend ses pixels au calque. */
    fun adjustPreview(a: AdjustV2?): Int = callInt { h ->
        if (a == null) {
            nativeAdjustPreview(h, null, null, null)
        } else {
            val p = a.pack()
            nativeAdjustPreview(h, p.floats, p.luts, p.ints)
        }
    }

    /** Applique les réglages aux pixels du calque actif (une entrée d'historique). */
    fun adjustV2Commit(a: AdjustV2): Int = callInt { h ->
        val p = a.pack()
        nativeAdjustV2Commit(h, p.floats, p.luts, p.ints)
    }

    /** Crée un calque de réglage ; renvoie son identifiant ou un code d'erreur. */
    fun adjustLayerAdd(parentId: Int, indexInParent: Int, a: AdjustV2): Int = callInt { h ->
        val p = a.pack()
        nativeAdjustLayerAdd(h, parentId, indexInParent, p.floats, p.luts, p.ints)
    }

    fun adjustLayerSet(id: Int, a: AdjustV2): Int = callInt { h ->
        val p = a.pack()
        nativeAdjustLayerSet(h, id, p.floats, p.luts, p.ints)
    }

    /** Réglages d'un calque de réglage ; `null` si [id] n'en est pas un. */
    fun adjustLayerGet(id: Int): AdjustV2? {
        val p = PackedAdjust()
        val rc = callInt { nativeAdjustLayerGet(it, id, p.floats, p.luts, p.ints) }
        return if (rc == EsquisseConstants.ES_OK) AdjustV2.unpack(p) else null
    }

    /** [layerId] : voir [CloneSourceMode]. */
    fun cloneSetSource(srcX: Float, srcY: Float, layerId: Int, aligned: Boolean): Int =
        callInt { nativeCloneSetSource(it, srcX, srcY, layerId, if (aligned) 1 else 0) }

    fun cloneClearSource(): Int = callInt { nativeCloneClearSource(it) }

    fun setTileablePreview(enabled: Boolean): Int = setTileablePreview(TileableMode.of(enabled))

    fun setTileablePreview(mode: TileableMode): Int = callInt { nativeSetTileablePreview(it, mode.engineCode) }

    fun canvasCrop(x: Int, y: Int, width: Int, height: Int): Int =
        canvasChange { nativeCanvasCrop(it, x, y, width, height) }

    private inline fun canvasChange(block: (Long) -> Int): Int {
        liquifySessionCurrent = false
        return callInt(block)
    }

    /** [anchor] : grille 3 x 3 (4 = centre) ; [resample] : le contenu suit la taille au lieu de rester à l'échelle 1:1. */
    fun canvasResize(newWidth: Int, newHeight: Int, anchor: Int, resample: Boolean): Int =
        canvasChange { nativeCanvasResize(it, newWidth, newHeight, anchor, if (resample) 1 else 0) }

    /** [op] : `EngineExtras.CANVAS_*`. */
    fun canvasTransform(op: Int): Int = canvasChange { nativeCanvasTransform(it, op) }

    /** Valeur absolue, bornée à ±20 px par le moteur : un second appel remplace le premier. */
    override fun selectionExpand(deltaPx: Float): Int = callInt { nativeSelectionExpand(it, deltaPx) }

    fun textLayerAdd(parentId: Int, indexInParent: Int, info: TextLayerInfo): Int = callInt { h ->
        nativeTextLayerAdd(
            h, parentId, indexInParent, textFloats(info), textInts(info),
            info.fontId.toByteArray(Charsets.UTF_8), TextLayerRules.clampText(info.text).toByteArray(Charsets.UTF_8),
        )
    }

    fun textLayerUpdate(id: Int, info: TextLayerInfo): Int = callInt { h ->
        nativeTextLayerUpdate(
            h, id, textFloats(info), textInts(info),
            info.fontId.toByteArray(Charsets.UTF_8), TextLayerRules.clampText(info.text).toByteArray(Charsets.UTF_8),
        )
    }

    /** Texte d'un calque texte ; `null` si [id] n'en est pas un. */
    fun textLayerGet(id: Int): TextLayerInfo? {
        val f = FloatArray(5)
        val n = IntArray(2)
        val font = ByteArray(EngineExtras.TEXT_FONT_ID_BYTES)
        val text = ByteArray(EngineExtras.TEXT_UTF8_BYTES)
        val rc = callInt { nativeTextLayerGet(it, id, f, n, font, text) }
        if (rc != EsquisseConstants.ES_OK) return null
        return TextLayerInfo(f[0], f[1], f[2], f[3], n[0], n[1], cString(font), cString(text), f[4])
    }

    // ---- Authenticité hors ligne (Lot P2A) ----

    /** Renseigne les drapeaux matériels/OS avant `strokeBegin` ou complète la durée monotone avant `strokeEnd`. */
    fun provenanceSetStrokeInputMeta(
        inputSourceFlags: Int,
        monoDurationMs: Long = 0L,
        interStrokePauseMs: Long = 0L,
    ): Int = callInt {
        nativeProvenanceSetStrokeInputMeta(it, inputSourceFlags and 0xFF, monoDurationMs, interStrokePauseMs)
    }

    /** Enregistre une ouverture (`1`) ou fermeture (`2`) de session hors tracé. */
    fun provenanceRecordSession(
        event: Int,
        activeSessionMs: Long,
        wallUtcEpochS: Long,
        engineVersion: String? = null,
        platform: String? = null,
    ): Int = callInt {
        nativeProvenanceRecordSession(it, event, activeSessionMs, wallUtcEpochS, engineVersion, platform)
    }

    /** Snapshot léger des compteurs de provenance du document ouvert (`null` si erreur). */
    fun provenanceGetSummary(): ProvenanceSummary? {
        assertGlThread()
        val h = handle
        if (h == 0L) return null
        val longs = LongArray(36)
        val bytes = ByteArray(101)
        val rc = nativeProvenanceGetSummary(h, longs, bytes)
        if (rc != EsquisseConstants.ES_OK) return null
        val docId = cString(bytes.copyOfRange(0, 37))
        val initialHash = bytes.copyOfRange(37, 69)
        val chainHead = bytes.copyOfRange(69, 101)
        return ProvenanceSummary(
            state = longs[0].toInt(),
            genesisMode = longs[1].toInt(),
            documentId = docId,
            initialStateSha256 = initialHash,
            chainHeadSha256 = chainHead,
            lastSeq = longs[2],
            recordCount = longs[3],
            createdUtcEpochS = longs[4],
            sessionCount = longs[5],
            activeDrawDurationMs = longs[6],
            strokeCount = longs[7],
            cancelledStrokeCount = longs[8],
            totalSampleCount = longs[9],
            undoCount = longs[10],
            redoCount = longs[11],
            fillCount = longs[12],
            transformCount = longs[13],
            adjustCount = longs[14],
            strokesByInput = longArrayOf(longs[15], longs[16], longs[17], longs[18], longs[19]),
            samplesWithHardwarePressure = longs[20],
            samplesWithTilt = longs[21],
            osVerifiedEventCount = longs[22],
            accessibilityGeneratedCount = longs[23],
            obscuredWindowCount = longs[24],
            pressureMeanMilli = longs[25],
            pressureStddevMilli = longs[26],
            speedMeanPxS = longs[27],
            speedStddevPxS = longs[28],
            pauseP50Ms = longs[29],
            pauseP90Ms = longs[30],
            cancelledRateBps = longs[31],
            importRecordCount = longs[32],
            selectiveUndoCount = longs[33],
            forkLayerCount = longs[34],
            textRecordCount = longs[35],
        )
    }

    /** Prépare les octets UTF-8 canoniques de `manifest.json` prêts à signer. */
    fun provenancePrepareManifest(
        engineVersion: String?,
        platform: String?,
        withPaper: Boolean,
        paperTextureCode: Int,
        canonicalPixelsSha256: ByteArray,
        phash64: Long,
        dhash64: Long,
        artifactFormat: String,
        artifactSha256: ByteArray,
        oraEntriesSha256: ByteArray? = null,
        sealedUtcEpochS: Long = System.currentTimeMillis() / 1000L,
    ): ProvenanceManifestResult {
        assertGlThread()
        val h = handle
        if (h == 0L) return ProvenanceManifestResult(EsquisseConstants.ES_ERR_STATE, null)
        val status = IntArray(1)
        val bytes = nativeProvenancePrepareManifest(
            handle = h,
            engineVersion = engineVersion,
            platform = platform,
            withPaper = if (withPaper) 1 else 0,
            paperTextureCode = paperTextureCode,
            canonicalPixelsSha256 = canonicalPixelsSha256,
            phash64 = phash64,
            dhash64 = dhash64,
            artifactFormat = artifactFormat,
            artifactSha256 = artifactSha256,
            hasOraEntries = if (oraEntriesSha256 != null) 1 else 0,
            oraEntriesSha256 = oraEntriesSha256,
            sealedUtcEpochS = sealedUtcEpochS,
            outStatus = status,
        )
        return ProvenanceManifestResult(status[0], bytes)
    }

    /** Exporte un PNG signé en une seule passe (chunk `esQp` + XMP optionnel). */
    fun exportPngWithProvenance(
        path: String,
        engineVersion: String?,
        platform: String?,
        withPaper: Boolean,
        paperTextureCode: Int,
        embedXmp: Boolean,
        sealedUtcEpochS: Long,
        signer: ProvenanceManifestSigner,
    ): Int = callInt {
        nativeExportPngWithProvenance(
            handle = it,
            path = path,
            engineVersion = engineVersion,
            platform = platform,
            withPaper = if (withPaper) 1 else 0,
            paperTextureCode = paperTextureCode,
            embedXmp = if (embedXmp) 1 else 0,
            sealedUtcEpochS = sealedUtcEpochS,
            signer = signer,
        )
    }

    /** Exporte une archive ORA signée (`META-INF/esquisse-proof.json`). */
    fun exportOraWithProvenance(
        path: String,
        engineVersion: String?,
        platform: String?,
        withPaper: Boolean,
        paperTextureCode: Int,
        sealedUtcEpochS: Long,
        signer: ProvenanceManifestSigner,
    ): Int = callInt {
        nativeExportOraWithProvenance(
            handle = it,
            path = path,
            engineVersion = engineVersion,
            platform = platform,
            withPaper = if (withPaper) 1 else 0,
            paperTextureCode = paperTextureCode,
            sealedUtcEpochS = sealedUtcEpochS,
            signer = signer,
        )
    }

    private fun textFloats(i: TextLayerInfo) = floatArrayOf(i.x, i.y, i.fontPx, i.angleDeg, i.letterSpacing)
    private fun textInts(i: TextLayerInfo) = intArrayOf(i.argb, i.align)

    private fun cString(bytes: ByteArray): String {
        val end = bytes.indexOf(0).let { if (it < 0) bytes.size else it }
        return String(bytes, 0, end, Charsets.UTF_8)
    }

    /** Début de trait avec la dynamique étendue ; [overrides] `null` = valeurs du preset. */
    fun strokeBeginDynamics(
        brush: Int,
        baseRadius: Float,
        colorArgb: Int,
        opacity: Float,
        seed: Long,
        viewScreenToCanvas: FloatArray,
        sx: Float,
        sy: Float,
        tMs: Double,
        pressure: Float,
        touchMajor: Float,
        tilt: Float,
        orientation: Float,
        overrides: BrushOverrides?,
        dynamics: BrushDynamics,
    ): Int = callInt { h ->
        val o = overrides ?: BrushOverrides()
        nativeStrokeBeginDynamics(
            h, brush, baseRadius, colorArgb, opacity, seed, viewScreenToCanvas,
            sx, sy, tMs, pressure, touchMajor, tilt, orientation,
            floatArrayOf(o.grainStrength, o.hardness, o.speedSensitivity, o.scatter, o.tiltResponse, o.fixedAspect),
            intArrayOf(o.startStyle, o.endStyle, o.tipShape), o.wetPickup,
            dynamics.floats(), dynamics.ints(),
        )
    }

    /** Enregistre une pointe bitmap (alpha 8 bits, [w] x [h]) sous [tipId] pour cette session. */
    fun brushTipRegister(tipId: Int, alpha: ByteArray, w: Int, h: Int): Int =
        callInt { nativeBrushTipRegister(it, tipId, alpha, w, h) }

    /**
     * Rend un aperçu de trait suréchantillonné (2×) en RGBA prémultiplié via le moteur CPU **avec** accès aux
     * pointes bitmap enregistrées sur cette session. Doit être appelé sur le thread du moteur.
     */
    fun renderBrushPreview(
        brush: Int,
        baseRadius: Float,
        colorArgb: Int,
        opacity: Float,
        overrides: BrushOverrides?,
        dynamics: BrushDynamics?,
        outW: Int,
        outH: Int,
        outRgba: ByteArray,
    ): Int = callInt { h ->
        val of = overrides?.let {
            floatArrayOf(it.grainStrength, it.hardness, it.speedSensitivity, it.scatter, it.tiltResponse, it.fixedAspect)
        }
        val oi = overrides?.let { intArrayOf(it.startStyle, it.endStyle, it.tipShape) }
        nativeRenderBrushPreview(
            h, brush, baseRadius, colorArgb, opacity,
            of, oi, dynamics?.floats(), dynamics?.ints(),
            outW, outH, outRgba,
        )
    }

    fun setPerspectiveGuides(vpCount: Int, vpXy: FloatArray, snap: Boolean): Int =
        callInt { nativeSetPerspectiveGuides(it, vpCount, vpXy, if (snap) 1 else 0) }

    fun setReferenceLayer(id: Int): Int =
        callInt { nativeSetReferenceLayer(it, id) }

    fun setShapeGuide(
        type: Int,
        cx: Float,
        cy: Float,
        rx: Float,
        ry: Float,
        angleDeg: Float,
        snap: Boolean,
    ): Int = callInt { nativeSetShapeGuide(it, type, cx, cy, rx, ry, angleDeg, if (snap) 1 else 0) }

    override fun fillGradient(
        x0: Float,
        y0: Float,
        x1: Float,
        y1: Float,
        color0: Int,
        color1: Int,
        type: Int,
    ): Int = callInt { nativeFillGradient(it, x0, y0, x1, y1, color0, color1, type) }

    fun fillPattern(patternId: Int, scale: Float, angleDeg: Float, argb: Int): Int =
        callInt { nativeFillPattern(it, patternId, scale, angleDeg, argb) }

    fun renderText(
        fontTtf: ByteArray,
        text: String,
        x: Float,
        y: Float,
        fontPx: Float,
        argb: Int,
        align: Int,
        angleDeg: Float = 0f,
    ): Int = callInt { nativeRenderText(it, fontTtf, text, x, y, fontPx, argb, align, angleDeg) }

    /** 1 = image copiée dans [out], 0 = fin, négatif = erreur. */
    fun timelapseNext(out: ByteArray): Int = callInt { nativeTimelapseNext(it, out, dims) }

    fun timelapseClose() {
        assertGlThread()
        val h = handle
        if (h != 0L) nativeTimelapseClose(h)
    }

    /** Expérimentations A/B (variante « mesure »), voir es_set_experiments. */
    fun setExperiments(flags: Int): Int {
        assertGlThread()
        return callInt { nativeSetExperiments(it, flags) }
    }

    /** Travail de fond par tranches : 1 s'il en reste, 0 sinon. */
    fun idle(budgetUs: Int): Int {
        assertGlThread()
        val h = handle
        return if (h != 0L) nativeIdle(h, budgetUs) else 0
    }

    /** Dimensions de la dernière image renvoyée par [layerThumbnail], [renderThumbnail], [historyPreview] ou [timelapseNext]. */
    val lastWidth: Int get() = dims[0]
    val lastHeight: Int get() = dims[1]

    override fun destroy() {
        assertGlThread()
        synchronized(lifecycleLock) {
            val h = handle
            if (h != 0L) {
                handle = 0L
                nativeDestroy(h)
            }
        }
    }

    private external fun nativeCreate(
        budgetBytes: Long,
        canvasW: Int,
        canvasH: Int,
        dpPerPx: Float,
    ): Long

    private external fun nativeDestroy(handle: Long)
    private external fun nativeDocOpen(handle: Long, dir: String): Int
    private external fun nativeDocCheckpoint(handle: Long): Int
    private external fun nativeDocClose(handle: Long): Int
    private external fun nativeLayerAdd(handle: Long, index: Int): Int
    private external fun nativeLayerRemove(handle: Long, id: Int): Int
    private external fun nativeLayerSetActive(handle: Long, id: Int): Int
    private external fun nativeLayerSetProps(
        handle: Long,
        id: Int,
        opacity: Float,
        blendMode: Int,
        visible: Boolean,
        alphaLock: Boolean,
        clip: Boolean,
    ): Int

    private external fun nativeStrokeBegin(
        handle: Long,
        brush: Int,
        baseRadius: Float,
        color: Int,
        opacity: Float,
        seed: Long,
        viewScreenToCanvas: FloatArray,
        sx: Float,
        sy: Float,
        tMs: Double,
        pressure: Float,
        touchMajor: Float,
        tilt: Float,
        orientation: Float,
    ): Int

    private external fun nativeStrokeBeginCustom(
        handle: Long,
        brush: Int,
        baseRadius: Float,
        color: Int,
        opacity: Float,
        seed: Long,
        viewScreenToCanvas: FloatArray,
        sx: Float,
        sy: Float,
        tMs: Double,
        pressure: Float,
        touchMajor: Float,
        tilt: Float,
        orientation: Float,
        grainStrength: Float,
        hardness: Float,
        speedSensitivity: Float,
        startStyle: Int,
        endStyle: Int,
        scatter: Float,
        tiltResponse: Float,
        fixedAspect: Float,
        tipShape: Int,
        wetPickup: Float,
    ): Int

    private external fun nativeStrokeAdd(
        handle: Long,
        floats: FloatArray,
        timestamps: DoubleArray,
        count: Int,
    ): Int

    private external fun nativeStrokeCancel(handle: Long): Int
    private external fun nativeStrokeEnd(handle: Long): Int
    private external fun nativeUndo(handle: Long): Int
    private external fun nativeRedo(handle: Long): Int
    private external fun nativeHistoryState(handle: Long): Int
    private external fun nativeHistoryTopId(handle: Long): Long
    private external fun nativeGlInit(handle: Long): Int
    private external fun nativeGlRelease(handle: Long)
    private external fun nativeRenderFront(
        handle: Long,
        viewCanvasToScreen: FloatArray,
        predFloats: FloatArray?,
        predTimestamps: DoubleArray?,
        predCount: Int,
        tipOut: FloatArray?,
    ): Boolean

    private external fun nativeRenderFull(handle: Long, viewCanvasToScreen: FloatArray)
    private external fun nativeTrim(handle: Long, level: Int)
    private external fun nativeMemStatsGet(handle: Long, outStats: LongArray)

    private external fun nativeCreateHeadless(
        budgetBytes: Long,
        canvasW: Int,
        canvasH: Int,
        dpPerPx: Float,
    ): Long

    private external fun nativeLayerCount(handle: Long): Int
    private external fun nativeLayerGet(handle: Long, index: Int, ints: IntArray, floats: FloatArray): String?
    private external fun nativeLayerSetMask(handle: Long, id: Int, fromSelection: Int): Int
    private external fun nativeSetLimits(handle: Long, maxGroupDepth: Int, maxLayers: Int): Int
    private external fun nativeNodeCount(handle: Long): Int
    private external fun nativeNodeGet(handle: Long, index: Int, ints: IntArray, floats: FloatArray): String?
    private external fun nativeGroupAdd(handle: Long, parentId: Int, indexInParent: Int): Int
    private external fun nativeGroupWrap(handle: Long, ids: IntArray): Int
    private external fun nativeLayerReparent(handle: Long, id: Int, newParentId: Int, indexInParent: Int): Int
    private external fun nativeGroupUngroup(handle: Long, id: Int): Int
    private external fun nativeGroupRemove(handle: Long, id: Int): Int
    private external fun nativeGroupFlatten(handle: Long, id: Int): Int
    private external fun nativeGroupSetExpanded(handle: Long, id: Int, expanded: Int): Int
    private external fun nativeMaskAdd(handle: Long, nodeId: Int, mode: Int): Int
    private external fun nativeMaskRemove(handle: Long, nodeId: Int, apply: Int): Int
    private external fun nativeMaskInvert(handle: Long, nodeId: Int): Int
    private external fun nativeMaskSetEnabled(handle: Long, nodeId: Int, enabled: Int): Int
    private external fun nativeMaskThumbnail(handle: Long, nodeId: Int, maxSide: Int, out: ByteArray, dims: IntArray): Int
    private external fun nativeEditTargetSet(handle: Long, target: Int): Int
    private external fun nativeEditTargetGet(handle: Long): Int
    private external fun nativeEditTargetSetNode(handle: Long, nodeId: Int): Int
    private external fun nativeLayerMove(handle: Long, id: Int, newIndex: Int): Int
    private external fun nativeLayerSetName(handle: Long, id: Int, name: String): Int
    private external fun nativeLayerThumbnail(
        handle: Long,
        id: Int,
        maxSide: Int,
        out: ByteArray,
        dims: IntArray,
    ): Int

    private external fun nativeSetSymmetry(handle: Long, mode: Int, cx: Float, cy: Float, count: Int): Int
    private external fun nativeSetSymmetryOrganic(handle: Long, amount: Float): Int
    private external fun nativeSetFillUnder(handle: Long, px: Int): Int
    private external fun nativeLayerSetRelief(handle: Long, id: Int, enabled: Boolean): Int
    private external fun nativeLayerGetRelief(handle: Long, id: Int): Int
    private external fun nativeSetInputOptions(handle: Long, pullDp: Float, quickShape: Int): Int
    private external fun nativeSetShading(handle: Long, on: Int, tiltRad: Float): Int
    private external fun nativeSetStabilization(handle: Long, amount: Float): Int
    private external fun nativeSetSimSpeed(handle: Long, minDpPerMs: Float, rangeDpPerMs: Float): Int
    private external fun nativeSetPerfProfile(
        handle: Long, pboRing: Int, readbackPerFrame: Int, readbackHighWater: Int, undoRamBytes: Int,
        workerBuffers: Int, gpuUndoTiles: Int,
    ): Int
    private external fun nativeStrokeConstrain(handle: Long, constrained: Int): Int
    private external fun nativeStrokeShapeState(handle: Long): Int
    private external fun nativeSetPresentOptions(
        handle: Long,
        paper: Int,
        grain: Float,
        grayscale: Int,
        grid: Int,
        spacing: Float,
        gridColor: Int,
    ): Int

    private external fun nativePickColor(handle: Long, cx: Float, cy: Float): Long
    private external fun nativePickColorLayer(handle: Long, cx: Float, cy: Float, layerId: Int): Long
    private external fun nativeReadCompositePatch(handle: Long, x: Int, y: Int, w: Int, h: Int, out: ByteArray): Int
    private external fun nativeFill(
        handle: Long,
        cx: Float,
        cy: Float,
        argb: Int,
        tolerance: Float,
        gapPx: Int,
        referenceAll: Int,
    ): Int

    private external fun nativeImportImage(
        handle: Long,
        rgba: java.nio.ByteBuffer,
        w: Int,
        h: Int,
        mode: Int,
    ): Int

    private external fun nativeExportOra(handle: Long, path: String): Int
    private external fun nativeExportPsd(handle: Long, path: String): Int
    private external fun nativeExportPngRegion(
        handle: Long, path: String, left: Int, top: Int, right: Int, bottom: Int,
    ): Int
    private external fun nativeExportPng(handle: Long, path: String, withPaper: Int): Int
    private external fun nativeExportSvg(handle: Long, path: String, flags: Int): Int
    private external fun nativeImportSvgLayer(handle: Long, path: String): Int
    private external fun nativeVectorLayerAdd(handle: Long, parentId: Int, indexInParent: Int): Int
    private external fun nativeVectorPathCount(handle: Long, layerId: Int): Int
    private external fun nativeVectorPathGet(
        handle: Long,
        layerId: Int,
        pathIndex: Int,
        outHeaderInts: IntArray,
        outHeaderFloats: FloatArray,
        outNodes: FloatArray?,
    ): Int
    private external fun nativeVectorPathHit(
        handle: Long,
        layerId: Int,
        cx: Float,
        cy: Float,
        tolerancePx: Float,
    ): Int
    private external fun nativeVectorPathAdd(
        handle: Long,
        layerId: Int,
        headerInts: IntArray,
        headerFloats: FloatArray,
        nodesArr: FloatArray,
        nodeCount: Int,
    ): Int
    private external fun nativeVectorPathUpdate(
        handle: Long,
        layerId: Int,
        pathIndex: Int,
        headerInts: IntArray,
        headerFloats: FloatArray,
        nodesArr: FloatArray,
        nodeCount: Int,
    ): Int
    private external fun nativeVectorPathRemove(handle: Long, layerId: Int, pathIndex: Int): Int
    private external fun nativeVectorPathTranslate(
        handle: Long,
        layerId: Int,
        pathIndex: Int,
        dx: Float,
        dy: Float,
    ): Int
    private external fun nativeVectorLayerRasterize(handle: Long, layerId: Int): Int
    private external fun nativeVectorEraserSkipped(handle: Long): Int
    private external fun nativeVectorEraseIntersection(handle: Long, layerId: Int, cx: Float, cy: Float, tol: Float): Int
    private external fun nativeShadingPass(
        handle: Long, sourceId: Int, lightX: Float, lightY: Float, distancePx: Int, argb: Int,
    ): Int
    private external fun nativeExportJpg(handle: Long, path: String, quality: Int): Int
    private external fun nativeExportBand(
        handle: Long,
        scale: Float,
        y0: Int,
        rows: Int,
        out: ByteArray,
        outSize: Int,
    ): Int

    private external fun nativeRenderThumbnail(
        handle: Long, maxSide: Int, out: ByteArray, dims: IntArray, frameId: Int, bgLayerId: Int,
    ): Int
    private external fun nativeThumbnailStep(
        handle: Long, maxSide: Int, restart: Boolean, budgetUs: Int, out: ByteArray, dims: IntArray,
    ): Int
    private external fun nativeHistoryCount(handle: Long): Int
    private external fun nativeHistoryFork(handle: Long, step: Int, destDir: String): Int
    private external fun nativeMergePeer(handle: Long, peerDir: String, label: String, counts: IntArray): Int
    private external fun nativeHistoryRestyleFork(
        handle: Long, step: Int, argb: Int, baseRadius: Float, opacity: Float, destDir: String,
    ): Int
    private external fun nativeHistoryMarkers(handle: Long): IntArray
    private external fun nativeHistoryForkLayer(handle: Long, step: Int, layerId: Int): Int
    private external fun nativeHistoryStrokeAt(handle: Long, x: Float, y: Float, tolerance: Float): Int
    private external fun nativeHistoryCanSelectiveUndo(handle: Long, step: Int): Int
    private external fun nativeHistorySelectiveUndo(handle: Long, step: Int): Int
    private external fun nativeTimelapseSetHiddenLayers(handle: Long, ids: IntArray): Int
    private external fun nativeTimelapseOpenRange(
        handle: Long,
        maxSide: Int,
        strokesPerFrame: Int,
        startStep: Int,
        endStep: Int,
    ): Int
    private external fun nativeSetAnimationOptions(
        handle: Long,
        mode: Int,
        activeLayer: Int,
        prevLayer: Int,
        nextLayer: Int,
        prevAlpha: Float,
        nextAlpha: Float,
        bgLayer: Int,
    ): Int
    private external fun nativeExportAnimationGif(
        handle: Long,
        path: String,
        maxSide: Int,
        frameLayerIds: IntArray,
        frameHolds: IntArray,
        bgLayerId: Int,
        fps: Int,
    ): Int
    private external fun nativeLayerSetGroupHidden(handle: Long, ids: IntArray): Int
    private external fun nativeLayerCopyGroup(handle: Long, ids: IntArray, name: String, opacity: Float, blendMode: Int): Int
    private external fun nativeLayerDuplicate(handle: Long, id: Int): Int
    private external fun nativeSetCopySuffix(handle: Long, suffix: String): Int
    private external fun nativeLayerMergeDown(handle: Long, id: Int): Int
    private external fun nativeLayerClear(handle: Long, id: Int): Int
    private external fun nativeLayerFlip(handle: Long, id: Int, horizontal: Int): Int
    private external fun nativeAdjustPreview(handle: Long, floats: FloatArray?, luts: ByteArray?, ints: IntArray?): Int
    private external fun nativeAdjustV2Commit(handle: Long, floats: FloatArray, luts: ByteArray, ints: IntArray): Int
    private external fun nativeAdjustLayerAdd(
        handle: Long,
        parentId: Int,
        indexInParent: Int,
        floats: FloatArray,
        luts: ByteArray,
        ints: IntArray,
    ): Int
    private external fun nativeAdjustLayerSet(
        handle: Long,
        id: Int,
        floats: FloatArray,
        luts: ByteArray,
        ints: IntArray,
    ): Int
    private external fun nativeAdjustLayerGet(
        handle: Long,
        id: Int,
        floats: FloatArray,
        luts: ByteArray,
        ints: IntArray,
    ): Int
    private external fun nativeCloneSetSource(handle: Long, srcX: Float, srcY: Float, layerId: Int, aligned: Int): Int
    private external fun nativeCloneClearSource(handle: Long): Int
    private external fun nativeSetTileablePreview(handle: Long, mode: Int): Int
    private external fun nativeLayerSetOpacityPreview(handle: Long, id: Int, opacity: Float): Int
    private external fun nativeSetGridSnap(handle: Long, enabled: Int, gridType: Int, spacingPx: Float): Int
    private external fun nativeDocImportedPaper(
        handle: Long,
        outInts: IntArray,
        outFloats: FloatArray,
        grainIdOut: ByteArray,
    ): Int
    private external fun nativeLiquifyBeginSession(handle: Long): Int
    private external fun nativeLiquifyEndSession(handle: Long): Int
    private external fun nativeCanvasCrop(handle: Long, x: Int, y: Int, width: Int, height: Int): Int
    private external fun nativeCanvasResize(handle: Long, newWidth: Int, newHeight: Int, anchor: Int, resample: Int): Int
    private external fun nativeCanvasTransform(handle: Long, op: Int): Int
    private external fun nativeSelectionExpand(handle: Long, deltaPx: Float): Int
    private external fun nativeTextLayerAdd(
        handle: Long,
        parentId: Int,
        indexInParent: Int,
        floats: FloatArray,
        ints: IntArray,
        fontId: ByteArray,
        text: ByteArray,
    ): Int
    private external fun nativeTextLayerUpdate(
        handle: Long,
        id: Int,
        floats: FloatArray,
        ints: IntArray,
        fontId: ByteArray,
        text: ByteArray,
    ): Int
    private external fun nativeTextLayerGet(
        handle: Long,
        id: Int,
        floats: FloatArray,
        ints: IntArray,
        fontOut: ByteArray,
        textOut: ByteArray,
    ): Int
    private external fun nativeStrokeBeginDynamics(
        handle: Long,
        brush: Int,
        baseRadius: Float,
        color: Int,
        opacity: Float,
        seed: Long,
        viewScreenToCanvas: FloatArray,
        sx: Float,
        sy: Float,
        tMs: Double,
        pressure: Float,
        touchMajor: Float,
        tilt: Float,
        orientation: Float,
        overrideFloats: FloatArray,
        overrideInts: IntArray,
        wetPickup: Float,
        dynamicsFloats: FloatArray,
        dynamicsInts: IntArray,
    ): Int
    private external fun nativeBrushTipRegister(handle: Long, tipId: Int, alpha: ByteArray, w: Int, h: Int): Int
    private external fun nativeSetPerspectiveGuides(
        handle: Long,
        vpCount: Int,
        vpXy: FloatArray,
        snap: Int,
    ): Int

    private external fun nativeSetReferenceLayer(handle: Long, id: Int): Int
    private external fun nativeSetShapeGuide(
        handle: Long,
        type: Int,
        cx: Float,
        cy: Float,
        rx: Float,
        ry: Float,
        angleDeg: Float,
        snap: Int,
    ): Int
    private external fun nativeFillGradient(
        handle: Long,
        x0: Float,
        y0: Float,
        x1: Float,
        y1: Float,
        color0: Int,
        color1: Int,
        type: Int,
    ): Int
    private external fun nativeFillPattern(
        handle: Long,
        patternId: Int,
        scale: Float,
        angleDeg: Float,
        argb: Int,
    ): Int
    private external fun nativeRenderText(
        handle: Long,
        fontTtf: ByteArray,
        text: String,
        x: Float,
        y: Float,
        fontPx: Float,
        argb: Int,
        align: Int,
        angleDeg: Float,
    ): Int
    private external fun nativeHistoryPreview(
        handle: Long,
        step: Int,
        maxSide: Int,
        out: ByteArray,
        dims: IntArray,
    ): Int

    private external fun nativeHistoryStepLayer(handle: Long, step: Int): Int
    private external fun nativeHistorySelectiveFade(handle: Long, step: Int, keep: Float): Int
    private external fun nativeHistorySelectivePreview(
        handle: Long,
        step: Int,
        keep: Float,
        maxSide: Int,
        out: ByteArray,
        dims: IntArray,
    ): Int

    private external fun nativeSelectionLasso(handle: Long, xy: FloatArray, n: Int, mode: Int): Int
    private external fun nativeSelectionMagicWand(
        handle: Long,
        cx: Float,
        cy: Float,
        tolerance: Float,
        gapPx: Int,
        referenceAll: Int,
        mode: Int,
    ): Int
    private external fun nativeSelectionFromLayerAlpha(handle: Long, layerId: Int, mode: Int): Int
    private external fun nativeSelectionFeather(handle: Long, radiusPx: Float): Int
    private external fun nativeSelectionSetVeil(handle: Long, alpha: Float): Int
    private external fun nativeSelectionAll(handle: Long): Int
    private external fun nativeSelectionInvert(handle: Long): Int
    private external fun nativeSelectionClear(handle: Long): Int
    private external fun nativeSelectionBounds(handle: Long, out: FloatArray): Int
    private external fun nativeSelectionErase(handle: Long): Int
    private external fun nativeSelectionToNewLayer(handle: Long, cut: Int): Int
    private external fun nativeTransformBegin(handle: Long): Int
    private external fun nativeTransformUpdate(handle: Long, m: FloatArray): Int
    private external fun nativeTransformUpdateMesh(handle: Long, xy18: FloatArray): Int
    private external fun nativeLiquifyStroke(
        handle: Long,
        mode: Int,
        radiusPx: Float,
        strength: Float,
        xy: FloatArray,
        pressure: FloatArray?,
        nPoints: Int,
    ): Int
    private external fun nativeLiquifyPreview(
        handle: Long,
        mode: Int,
        radiusPx: Float,
        strength: Float,
        xy: FloatArray,
        pressure: FloatArray?,
        nPoints: Int,
    ): Int
    private external fun nativeLiquifyPreviewCancel(handle: Long): Int
    private external fun nativeTransformCommit(handle: Long): Int
    private external fun nativeTransformCancel(handle: Long): Int
    private external fun nativeTransformActive(handle: Long): Int
    private external fun nativeTimelapseOpen(handle: Long, maxSide: Int, strokesPerFrame: Int): Int
    private external fun nativeTimelapseNext(handle: Long, out: ByteArray, dims: IntArray): Int
    private external fun nativeTimelapseClose(handle: Long)
    private external fun nativeHistoryPreviewEnd(handle: Long)
    private external fun nativeIdle(handle: Long, budgetUs: Int): Int
    private external fun nativeSetExperiments(handle: Long, flags: Int): Int
    private external fun nativeProvenanceSetStrokeInputMeta(
        handle: Long,
        inputSourceFlags: Int,
        monoDurationMs: Long,
        interStrokePauseMs: Long,
    ): Int

    private external fun nativeProvenanceRecordSession(
        handle: Long,
        event: Int,
        activeSessionMs: Long,
        wallUtcEpochS: Long,
        engineVersion: String?,
        platform: String?,
    ): Int

    private external fun nativeProvenanceGetSummary(
        handle: Long,
        outLongs: LongArray,
        outBytes: ByteArray,
    ): Int

    private external fun nativeProvenancePrepareManifest(
        handle: Long,
        engineVersion: String?,
        platform: String?,
        withPaper: Int,
        paperTextureCode: Int,
        canonicalPixelsSha256: ByteArray,
        phash64: Long,
        dhash64: Long,
        artifactFormat: String,
        artifactSha256: ByteArray,
        hasOraEntries: Int,
        oraEntriesSha256: ByteArray?,
        sealedUtcEpochS: Long,
        outStatus: IntArray,
    ): ByteArray?

    private external fun nativeExportPngWithProvenance(
        handle: Long,
        path: String,
        engineVersion: String?,
        platform: String?,
        withPaper: Int,
        paperTextureCode: Int,
        embedXmp: Int,
        sealedUtcEpochS: Long,
        signer: ProvenanceManifestSigner,
    ): Int

    private external fun nativeExportOraWithProvenance(
        handle: Long,
        path: String,
        engineVersion: String?,
        platform: String?,
        withPaper: Int,
        paperTextureCode: Int,
        sealedUtcEpochS: Long,
        signer: ProvenanceManifestSigner,
    ): Int

    companion object {
        /** Taille du tableau rempli par `nativeNodeGet`. */
        private const val NODE_INT_COUNT = 12
        private const val VECTOR_HEADER_INT_COUNT = 7
        private const val VECTOR_HEADER_FLOAT_COUNT = 2
        private const val VECTOR_NODE_FLOAT_STRIDE = 7

        /**
         * Calibration sur deux gestes d'un contact, sans moteur ni document. Renvoie les réglages à appliquer et le
         * tremblement mesuré sans lissage (dp, < 0 : non mesuré).
         */
        fun calibrate(steady: RawSampleBuffer, varied: RawSampleBuffer, dpPerPx: Float): Pair<CalibrationMeasure, Float> {
            System.loadLibrary("esquisse")
            val v = FloatArray(10)
            val rc = nativeCalibrate(
                steady.floats, steady.timestamps, steady.count,
                varied.floats, varied.timestamps, varied.count, dpPerPx, v,
            )
            if (rc != EsquisseConstants.ES_OK) return CalibrationMeasure() to -1f
            val measure = CalibrationMeasure(
                stabilizationPct = if (v[0] > 0f) v[1].toInt() else null,
                pressureBounds = if (v[4] > 0f) v[5] to v[6] else null,
                simSpeed = if (v[7] > 0f) v[8] to v[9] else null,
            )
            return measure to v[2]
        }

        @JvmStatic
        private external fun nativeCalibrate(
            steadyFloats: FloatArray, steadyTimes: DoubleArray, steadyCount: Int,
            variedFloats: FloatArray, variedTimes: DoubleArray, variedCount: Int, dpPerPx: Float, out: FloatArray,
        ): Int

        const val PROVENANCE_LEGACY_UNCHAINED = 0
        const val PROVENANCE_CHAINED = 1
        const val PROVENANCE_SESSION_OPEN = 1
        const val PROVENANCE_SESSION_CLOSE = 2

        const val REPLAY_VERIFIED_FULL = 0
        const val REPLAY_VERIFIED_TOLERANCE = 1
        const val REPLAY_ERR_INVALID_JOURNAL = 2
        const val REPLAY_ERR_CHAIN_MISMATCH = 3
        const val REPLAY_ERR_STATS_MISMATCH = 4
        const val REPLAY_ERR_PIXELS_MISMATCH = 5
        const val REPLAY_ERR_IO = 6
        const val REPLAY_ERR_UNSUPPORTED = 7

        const val RECEIPT_UNKNOWN = 0
        const val RECEIPT_RFC3161 = 1
        const val RECEIPT_OPENTIMESTAMPS = 2

        const val RECEIPT_STATUS_VALID = 0
        const val RECEIPT_STATUS_UNKNOWN_FORMAT = 1
        const val RECEIPT_STATUS_MALFORMED = 2
        const val RECEIPT_STATUS_UNSUPPORTED_VERSION = 3
        const val RECEIPT_STATUS_UNSUPPORTED_ALGORITHM = 4
        const val RECEIPT_STATUS_DIGEST_MISMATCH = 5
        const val RECEIPT_STATUS_REFUSED = 6

        /**
         * Rend un aperçu de trait suréchantillonné (2×) hors du thread GL, sans verrou ni instance ouverte
         * (n'affecte jamais la latence du tracé). Ne lit pas les pointes bitmap de session.
         */
        fun renderBrushPreviewStateless(
            brush: Int,
            baseRadius: Float,
            colorArgb: Int,
            opacity: Float,
            overrides: BrushOverrides?,
            dynamics: BrushDynamics?,
            outW: Int,
            outH: Int,
            outRgba: ByteArray,
        ): Int {
            val of = overrides?.let {
                floatArrayOf(
                    it.grainStrength,
                    it.hardness,
                    it.speedSensitivity,
                    it.scatter,
                    it.tiltResponse,
                    it.fixedAspect,
                )
            }
            val oi = overrides?.let { intArrayOf(it.startStyle, it.endStyle, it.tipShape) }
            return nativeRenderBrushPreview(
                0L, brush, baseRadius, colorArgb, opacity,
                of, oi, dynamics?.floats(), dynamics?.ints(),
                outW, outH, outRgba,
            )
        }

        @JvmStatic
        private external fun nativeRenderBrushPreview(
            handle: Long,
            brush: Int,
            baseRadius: Float,
            colorArgb: Int,
            opacity: Float,
            overrideFloats: FloatArray?,
            overrideInts: IntArray?,
            dynFloats: FloatArray?,
            dynInts: IntArray?,
            outW: Int,
            outH: Int,
            outRgba: ByteArray,
        ): Int

        init {
            System.loadLibrary("esquisse")
        }
    }
}

/** Lien d'un calque vers le calque [layerId] du feuillet [sheetId] du même carnet. */
data class SheetLink(val sheetId: String, val layerId: Int, val readable: Boolean)

/** Calque d'un feuillet fermé qu'un autre feuillet peut lier ; [rank] : 1 = calque du bas. */
data class LinkableLayer(val id: Int, val rank: Int, val name: String)

/** Callback appelé par le moteur C++ lors de l'export PNG/ORA signé. */
fun interface ProvenanceManifestSigner {
    fun signManifest(manifestUtf8: ByteArray): ByteArray?
}

data class ProvenanceManifestResult(
    val rc: Int,
    val manifestBytes: ByteArray?,
)

data class ProvenanceSummary(
    val state: Int,
    val genesisMode: Int,
    val documentId: String,
    val initialStateSha256: ByteArray,
    val chainHeadSha256: ByteArray,
    val lastSeq: Long,
    val recordCount: Long,
    val createdUtcEpochS: Long,
    val sessionCount: Long,
    val activeDrawDurationMs: Long,
    val strokeCount: Long,
    val cancelledStrokeCount: Long,
    val totalSampleCount: Long,
    val undoCount: Long,
    val redoCount: Long,
    val fillCount: Long,
    val transformCount: Long,
    val adjustCount: Long,
    val strokesByInput: LongArray,
    val samplesWithHardwarePressure: Long,
    val samplesWithTilt: Long,
    val osVerifiedEventCount: Long,
    val accessibilityGeneratedCount: Long,
    val obscuredWindowCount: Long,
    val pressureMeanMilli: Long,
    val pressureStddevMilli: Long,
    val speedMeanPxS: Long,
    val speedStddevPxS: Long,
    val pauseP50Ms: Long,
    val pauseP90Ms: Long,
    val cancelledRateBps: Long,
    val importRecordCount: Long,
    val selectiveUndoCount: Long,
    val forkLayerCount: Long,
    val textRecordCount: Long,
) {
    val isChained: Boolean get() = state == EsquisseEngine.PROVENANCE_CHAINED
}

data class NativeReceiptInspection(
    val rc: Int,
    val kind: Int,
    val status: Int,
    val hasGenTime: Boolean,
    val genTimeEpochS: Long,
    val genTimeUtc: String,
)

data class NativeReplayResult(
    val rc: Int,
    val verdict: Int,
    val canvasWidth: Int,
    val canvasHeight: Int,
    val replayedLastSeq: Long,
    val replayedRecordCount: Long,
    val replayedStrokeCount: Long,
    val replayedTotalSampleCount: Long,
    val replayedChainHeadSha256: ByteArray,
    val replayedPixelsSha256: ByteArray,
    val replayedPhash64: Long,
    val replayedDhash64: Long,
    val phashDistance: Int,
    val dhashDistance: Int,
    val maxChannelDiff: Int,
)

/** Fonctions du moteur qui n'ont pas besoin d'un document ouvert. */
object EsquisseFiles {
    init {
        System.loadLibrary("esquisse")
    }

    /** Construit une requête RFC 3161 (.tsq) pour un digest SHA-256 de 32 octets et un nonce de 8 octets. */
    fun provenanceBuildTsq(digest32: ByteArray, nonce8: ByteArray): ByteArray? {
        if (digest32.size != 32 || nonce8.size != 8) return null
        val status = IntArray(1)
        return nativeProvenanceBuildTsq(digest32, nonce8, status)
    }

    /** Inspecte localement un reçu `.tsr` ou `.ots` vis-à-vis de `expectedDigest32`. */
    fun provenanceInspectReceipt(bytes: ByteArray, expectedDigest32: ByteArray): NativeReceiptInspection {
        if (bytes.isEmpty() || expectedDigest32.size != 32) {
            return NativeReceiptInspection(
                rc = EsquisseConstants.ES_ERR_ARGUMENT,
                kind = EsquisseEngine.RECEIPT_UNKNOWN,
                status = EsquisseEngine.RECEIPT_STATUS_MALFORMED,
                hasGenTime = false,
                genTimeEpochS = 0L,
                genTimeUtc = "",
            )
        }
        val longs = LongArray(4)
        val genUtc = ByteArray(21)
        val rc = nativeProvenanceInspectReceipt(bytes, expectedDigest32, longs, genUtc)
        val end = genUtc.indexOf(0).let { if (it < 0) genUtc.size else it }
        return NativeReceiptInspection(
            rc = rc,
            kind = longs[0].toInt(),
            status = longs[1].toInt(),
            hasGenTime = longs[2] != 0L,
            genTimeEpochS = longs[3],
            genTimeUtc = String(genUtc, 0, end, Charsets.UTF_8),
        )
    }

    fun provenanceInspectPng(path: String): Pair<Int, String?> {
        val status = IntArray(1)
        val bytes = nativeProvenanceInspectPng(path, status)
        return status[0] to bytes?.toString(Charsets.UTF_8)
    }

    fun provenanceInspectOra(path: String): Pair<Int, String?> {
        val status = IntArray(1)
        val bytes = nativeProvenanceInspectOra(path, status)
        return status[0] to bytes?.toString(Charsets.UTF_8)
    }

    fun provenanceReplayVerify(
        journalPath: String,
        assetsDir: String? = null,
        tempWorkDir: String? = null,
        canvasW: Int = 0,
        canvasH: Int = 0,
        withPaper: Boolean = true,
        paperTintArgb: Int = 0xFFF7F4EE.toInt(),
        paperGrain: Float = 0.03f,
        expectedChainHeadSha256: ByteArray? = null,
        expectedPixelsSha256: ByteArray? = null,
        expectedPhash64: Long? = null,
        expectedDhash64: Long? = null,
        maxPhashDist: Int = 0,
        maxDhashDist: Int = 0,
        expectedStrokeCount: Long? = null,
        expectedTotalSampleCount: Long? = null,
        expectedLastSeq: Long? = null,
        referencePngPath: String? = null,
    ): NativeReplayResult {
        val longs = LongArray(12)
        val bytes = ByteArray(64)
        val hasPhash = expectedPhash64 != null && expectedDhash64 != null
        val hasCounts = expectedStrokeCount != null && expectedTotalSampleCount != null && expectedLastSeq != null
        val rc = nativeProvenanceReplayVerify(
            journalPath = journalPath,
            assetsDir = assetsDir,
            tempWorkDir = tempWorkDir,
            canvasW = canvasW,
            canvasH = canvasH,
            withPaper = if (withPaper) 1 else 0,
            paperTintArgb = paperTintArgb,
            paperGrain = paperGrain,
            expectedChainHead = expectedChainHeadSha256,
            expectedPixelsSha256 = expectedPixelsSha256,
            hasExpectedPhash = if (hasPhash) 1 else 0,
            expectedPhash64 = expectedPhash64 ?: 0L,
            expectedDhash64 = expectedDhash64 ?: 0L,
            maxPhashDist = maxPhashDist,
            maxDhashDist = maxDhashDist,
            hasExpectedCounts = if (hasCounts) 1 else 0,
            expectedStrokeCount = expectedStrokeCount ?: 0L,
            expectedTotalSampleCount = expectedTotalSampleCount ?: 0L,
            expectedLastSeq = expectedLastSeq ?: 0L,
            referencePngPath = referencePngPath,
            outLongs = longs,
            outBytes = bytes,
        )
        return NativeReplayResult(
            rc = rc,
            verdict = longs[0].toInt(),
            canvasWidth = longs[1].toInt(),
            canvasHeight = longs[2].toInt(),
            replayedLastSeq = longs[3],
            replayedRecordCount = longs[4],
            replayedStrokeCount = longs[5],
            replayedTotalSampleCount = longs[6],
            replayedChainHeadSha256 = bytes.copyOfRange(0, 32),
            replayedPixelsSha256 = bytes.copyOfRange(32, 64),
            replayedPhash64 = longs[7],
            replayedDhash64 = longs[8],
            phashDistance = longs[9].toInt(),
            dhashDistance = longs[10].toInt(),
            maxChannelDiff = longs[11].toInt(),
        )
    }

    @JvmStatic
    private external fun nativeProvenanceBuildTsq(digest: ByteArray, nonce: ByteArray, outStatus: IntArray): ByteArray?

    @JvmStatic
    private external fun nativeProvenanceInspectReceipt(
        bytes: ByteArray,
        expectedDigest: ByteArray,
        outLongs: LongArray,
        outGenTimeUtc: ByteArray,
    ): Int

    @JvmStatic
    private external fun nativeProvenanceInspectPng(path: String, outStatus: IntArray): ByteArray?

    @JvmStatic
    private external fun nativeProvenanceInspectOra(path: String, outStatus: IntArray): ByteArray?

    @JvmStatic
    private external fun nativeProvenanceReplayVerify(
        journalPath: String,
        assetsDir: String?,
        tempWorkDir: String?,
        canvasW: Int,
        canvasH: Int,
        withPaper: Int,
        paperTintArgb: Int,
        paperGrain: Float,
        expectedChainHead: ByteArray?,
        expectedPixelsSha256: ByteArray?,
        hasExpectedPhash: Int,
        expectedPhash64: Long,
        expectedDhash64: Long,
        maxPhashDist: Int,
        maxDhashDist: Int,
        hasExpectedCounts: Int,
        expectedStrokeCount: Long,
        expectedTotalSampleCount: Long,
        expectedLastSeq: Long,
        referencePngPath: String?,
        outLongs: LongArray,
        outBytes: ByteArray,
    ): Int

    /**
     * Crée un nouveau document dans [destDir] à partir d'un `.ora` ou d'un `.psd`.
     * Renvoie le code du moteur ; [warnings] reçoit les avertissements (séparés par des sauts de ligne).
     */
    fun importDocument(srcPath: String, destDir: String, canvasMaxSide: Int, warnings: StringBuilder): Int {
        val buf = ByteArray(2048)
        val rc = nativeImportDocument(srcPath, destDir, canvasMaxSide, buf)
        val end = buf.indexOf(0).let { if (it < 0) buf.size else it }
        warnings.append(String(buf, 0, end, Charsets.UTF_8))
        return rc
    }

    /** Dimensions (largeur, hauteur) de la toile d'un document existant, ou null. */
    fun readDocSize(docDir: String): Pair<Int, Int>? {
        val dims = IntArray(2)
        return if (nativeReadDocSize(docDir, dims) == EsquisseConstants.ES_OK) dims[0] to dims[1] else null
    }

    /** Calques liables du dernier point de reprise de [docDir] ; vide si le feuillet est illisible. */
    fun linkableLayers(docDir: String): List<LinkableLayer> = nativeLinkableLayers(docDir).orEmpty().map { entry ->
        val (id, rank, name) = entry.split('\t', limit = 3)
        LinkableLayer(id.toInt(), rank.toInt(), name)
    }

    /** Dossiers des feuillets dont [docDir] dépend par un lien actif. */
    fun sheetDependencies(docDir: String): Set<String> =
        nativeSheetDependencies(docDir)?.split('\n')?.filter { it.isNotEmpty() }?.toSet().orEmpty()

    /**
     * Conversion RGBA8 -> YUV 4:2:0 en C++ dans des plans à tampons directs (mêmes formules que
     * `RgbaToYuvConverter`). Renvoie `false` si les plans ne conviennent pas : l'appelant utilise Kotlin.
     */
    fun rgbaToYuv420(
        rgba: ByteArray, srcW: Int, srcH: Int, dstW: Int, dstH: Int,
        yBuf: java.nio.ByteBuffer, yOff: Int, yRow: Int, yPix: Int,
        uBuf: java.nio.ByteBuffer, uOff: Int, uRow: Int, uPix: Int,
        vBuf: java.nio.ByteBuffer, vOff: Int, vRow: Int, vPix: Int,
    ): Boolean {
        if (!yBuf.isDirect || !uBuf.isDirect || !vBuf.isDirect) return false
        return nativeRgbaToYuv420(
            rgba, srcW, srcH, dstW, dstH,
            yBuf, yOff, yRow, yPix, uBuf, uOff, uRow, uPix, vBuf, vOff, vRow, vPix,
        ) == 1
    }

    @JvmStatic
    private external fun nativeRgbaToYuv420(
        rgba: ByteArray, srcW: Int, srcH: Int, dstW: Int, dstH: Int,
        yBuf: java.nio.ByteBuffer, yOff: Int, yRow: Int, yPix: Int,
        uBuf: java.nio.ByteBuffer, uOff: Int, uRow: Int, uPix: Int,
        vBuf: java.nio.ByteBuffer, vOff: Int, vRow: Int, vPix: Int,
    ): Int

    @JvmStatic
    private external fun nativeImportDocument(src: String, dest: String, maxSide: Int, warnings: ByteArray): Int

    @JvmStatic
    private external fun nativeReadDocSize(dir: String, dims: IntArray): Int

    @JvmStatic
    private external fun nativeLinkableLayers(dir: String): Array<String>?

    @JvmStatic
    private external fun nativeSheetDependencies(dir: String): String?
}
