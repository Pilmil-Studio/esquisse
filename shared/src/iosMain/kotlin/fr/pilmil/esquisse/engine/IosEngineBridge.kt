@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class)

package fr.pilmil.esquisse.engine

import cnames.structs.es_engine
import fr.pilmil.esquisse.native.*
import kotlinx.cinterop.ByteVar
import kotlinx.cinterop.CArrayPointer
import kotlinx.cinterop.COpaquePointer
import kotlinx.cinterop.CPointer
import kotlinx.cinterop.FloatVar
import kotlinx.cinterop.IntVar
import kotlinx.cinterop.StableRef
import kotlinx.cinterop.UByteVar
import kotlinx.cinterop.UIntVar
import kotlinx.cinterop.ULongVar
import kotlinx.cinterop.addressOf
import kotlinx.cinterop.alloc
import kotlinx.cinterop.allocArray
import kotlinx.cinterop.asStableRef
import kotlinx.cinterop.cstr
import kotlinx.cinterop.get
import kotlinx.cinterop.memScoped
import kotlinx.cinterop.pointed
import kotlinx.cinterop.ptr
import kotlinx.cinterop.reinterpret
import kotlinx.cinterop.set
import kotlinx.cinterop.sizeOf
import kotlinx.cinterop.staticCFunction
import kotlinx.cinterop.toKString
import kotlinx.cinterop.usePinned
import kotlinx.cinterop.value
import platform.posix.size_t
import kotlin.math.min

/** Statistiques mémoire du moteur (`es_mem_stats`). */
data class IosMemStats(
    val poolUsed: Long,
    val poolTotal: Long,
    val arenaBytes: Long,
    val undoRamBytes: Long,
    val tilesHot: Int,
    val tilesWarm: Int,
    val tilesCold: Int,
    val readbackPending: Int,
    val groupBufferBytes: Long,
    val maskTiles: Int,
)

/** Profil de travail de fond (`es_perf_profile`), à appliquer avant `glInit()`. */
data class IosPerfProfile(
    val pboRing: Int = 8,
    val readbackPerFrame: Int = 2,
    val readbackHighWater: Int = 96,
    val undoRamBytes: Int = 8 * 1024 * 1024,
    val workerBuffers: Int = 0,
    val gpuUndoTiles: Int = 0,
)

/** État d'un masque 8 bits (`es_mask_info`). */
data class IosMaskInfo(
    val present: Boolean,
    val enabled: Boolean,
    val defaultValue: Int,
    val tiles: Int,
)

/** Résultat d'un rendu hors écran ou miniature RGBA8. */
data class IosRgbaImage(
    val width: Int,
    val height: Int,
    val bytes: ByteArray,
)

/** Papier importé depuis un document `.ora` / `.psd` (`es_doc_imported_paper`). */
data class IosImportedPaper(
    val argb: Int,
    val strength: Float,
    val grainId: String,
)

/** Dynamique étendue d'une brosse (`es_brush_dynamics`). */
data class IosBrushDynamics(
    val spacingRatio: Float = -1f,
    val angleJitter: Float = -1f,
    val dwellBoost: Float = -1f,
    val grainAnchor: Int = -1,
    val hueJitter: Float = 0f,
    val satJitter: Float = 0f,
    val lightJitter: Float = 0f,
    val opacityJitter: Float = 0f,
    val contourNoise: Float = 0f,
    val dualTipShape: Int = -1,
    val dualTipScale: Float = 1f,
    val dualTipStrength: Float = 0f,
    val pressureGamma: Float = 1f,
    val bitmapTipId: Int = -1,
)

/** Réglages v2 et calques de réglage (`es_adjust_v2`). */
data class IosAdjustV2(
    val hueDeg: Float = 0f,
    val saturation: Float = 0f,
    val lightness: Float = 0f,
    val contrast: Float = 0f,
    val blurPx: Float = 0f,
    val curvesLuma: ByteArray = identityLut(),
    val curvesR: ByteArray = identityLut(),
    val curvesG: ByteArray = identityLut(),
    val curvesB: ByteArray = identityLut(),
    val balShadows: FloatArray = floatArrayOf(0f, 0f, 0f),
    val balMidtones: FloatArray = floatArrayOf(0f, 0f, 0f),
    val balHighlights: FloatArray = floatArrayOf(0f, 0f, 0f),
    val gradientMapEnabled: Boolean = false,
    val gradColor0: Int = 0xFF000000.toInt(),
    val gradColor1: Int = 0xFFFFFFFF.toInt(),
    val motionBlurPx: Float = 0f,
    val motionAngleDeg: Float = 0f,
    val radialBlurPx: Float = 0f,
    val radialCx: Float = 0f,
    val radialCy: Float = 0f,
    val sharpenAmount: Float = 0f,
    val grainAmount: Float = 0f,
    val halftonePx: Float = 0f,
) {
    companion object {
        fun identityLut(): ByteArray = ByteArray(256) { it.toByte() }
    }
}

/** Calque texte rééditable (`es_text_layer_info`). */
data class IosTextLayerInfo(
    val x: Float,
    val y: Float,
    val fontPx: Float,
    val angleDeg: Float,
    val argb: Int,
    val align: Int = 0,
    val fontId: String = "",
    val text: String = "",
    val letterSpacing: Float = 0f,
)

/** Options d'animation image par image (`es_animation_options`). */
data class IosAnimationOptions(
    val enabled: Boolean,
    val activeFrameLayer: Int,
    val prevFrameLayer: Int = -1,
    val nextFrameLayer: Int = -1,
    val onionPrevAlpha: Float = 0.30f,
    val onionNextAlpha: Float = 0.15f,
    val bgLayerId: Int = -1,
)

/**
 * Implémentation iOS / iPadOS de [EngineBridge] via `cinterop` vers `EsquisseEngine.xcframework`
 * et la façade Metal (`es_metal_backend_*`). Toutes les méthodes (hors [memStatsGet]) doivent être
 * appelées sur un unique thread.
 */
class IosEngineBridge(
    budgetBytes: Long,
    override val canvasWidth: Int,
    override val canvasHeight: Int,
    dpPerPx: Float,
    caMetalLayer: COpaquePointer? = null,
) : EngineBridge {
    private var backend: COpaquePointer? = es_metal_backend_create(caMetalLayer)
    private var engine: CPointer<es_engine>? = if (backend != null) {
        memScoped {
            val cfg = alloc<es_config>().apply {
                budget_bytes = budgetBytes.coerceIn(0L, UInt.MAX_VALUE.toLong()).toUInt()
                canvas_w = canvasWidth.toUInt()
                canvas_h = canvasHeight.toUInt()
                dp_per_px = dpPerPx
            }
            es_engine_create(cfg.ptr, backend)
        }
    } else {
        null
    }

    val isCreated: Boolean
        get() = engine != null

    // ---- Cycle de vie & rendu ----

    override fun docOpen(dir: String): Int = withEngine { es_doc_open(it, dir) }

    override fun docCheckpoint(): Int = withEngine { es_doc_checkpoint(it) }

    override fun docClose(): Int = withEngine { es_doc_close(it) }

    fun glInit(): Int = withEngine { es_gl_init(it) }

    fun glRelease() {
        engine?.let { es_gl_release(it) }
    }

    fun idle(budgetUs: Int): Int = withEngine { es_idle(it, budgetUs) }

    fun setPerfProfile(profile: IosPerfProfile): Int = withEngine { e ->
        memScoped {
            val p = alloc<es_perf_profile>().apply {
                pbo_ring = profile.pboRing.coerceAtLeast(0).toUInt()
                readback_per_frame = profile.readbackPerFrame.coerceAtLeast(0).toUInt()
                readback_high_water = profile.readbackHighWater.coerceAtLeast(0).toUInt()
                undo_ram_bytes = profile.undoRamBytes.coerceAtLeast(0).toUInt()
                worker_buffers = profile.workerBuffers.coerceAtLeast(0).toUInt()
                gpu_undo_tiles = profile.gpuUndoTiles.coerceAtLeast(0).toUInt()
            }
            es_set_perf_profile(e, p.ptr)
        }
    }

    fun memStatsGet(): IosMemStats = memScoped {
        val out = alloc<es_mem_stats>()
        es_mem_stats_get(engine, out.ptr)
        IosMemStats(
            poolUsed = out.pool_used.toLong(),
            poolTotal = out.pool_total.toLong(),
            arenaBytes = out.arena_bytes.toLong(),
            undoRamBytes = out.undo_ram_bytes.toLong(),
            tilesHot = out.tiles_hot.toInt(),
            tilesWarm = out.tiles_warm.toInt(),
            tilesCold = out.tiles_cold.toInt(),
            readbackPending = out.readback_pending.toInt(),
            groupBufferBytes = out.group_buffer_bytes.toLong(),
            maskTiles = out.mask_tiles.toInt(),
        )
    }

    fun docImportedPaper(): IosImportedPaper? {
        val e = engine ?: return null
        return memScoped {
            val argb = alloc<UIntVar>()
            val strength = alloc<FloatVar>()
            val hasPaper = alloc<IntVar>()
            val cap = 64
            val grainBuf = allocArray<ByteVar>(cap)
            val rc = es_doc_imported_paper(e, argb.ptr, strength.ptr, grainBuf, cap.toULong(), hasPaper.ptr)
            if (rc != EsquisseConstants.ES_OK || hasPaper.value == 0) return@memScoped null
            IosImportedPaper(
                argb = argb.value.toInt(),
                strength = strength.value,
                grainId = grainBuf.toKString(),
            )
        }
    }

    // ---- Calques & groupes imbriqués ----

    override fun layerAdd(index: Int): Int = withEngine { es_layer_add(it, index) }

    override fun layerRemove(id: Int): Int = withEngine { es_layer_remove(it, id) }

    override fun layerSetActive(id: Int): Int = withEngine { es_layer_set_active(it, id) }

    override fun layerSetProps(
        id: Int,
        opacity: Float,
        blendMode: Int,
        visible: Boolean,
        alphaLock: Boolean,
        clip: Boolean,
    ): Int = withEngine {
        es_layer_set_props(
            it,
            id,
            opacity,
            blendMode,
            if (visible) 1 else 0,
            if (alphaLock) 1 else 0,
            if (clip) 1 else 0,
        )
    }

    fun layerSetGroupHidden(layerIds: IntArray): Int = withEngine { e ->
        if (layerIds.isEmpty()) {
            es_layer_set_group_hidden(e, null, 0)
        } else {
            layerIds.usePinned { pinned ->
                es_layer_set_group_hidden(e, pinned.addressOf(0), layerIds.size)
            }
        }
    }

    fun layerSetMask(id: Int, fromSelection: Boolean): Int =
        withEngine { es_layer_set_mask(it, id, if (fromSelection) 1 else 0) }

    fun layerHasMask(id: Int): Boolean =
        withEngine { es_layer_has_mask(it, id) } > 0

    fun layerMove(id: Int, newIndex: Int): Int =
        withEngine { es_layer_move(it, id, newIndex) }

    fun layerSetName(id: Int, name: String): Int =
        withEngine { es_layer_set_name(it, id, name) }

    fun layerThumbnail(id: Int, maxSide: Int): IosRgbaImage? {
        val e = engine ?: return null
        if (maxSide <= 0) return null
        val out = ByteArray(maxSide * maxSide * 4)
        return memScoped {
            val w = alloc<IntVar>()
            val h = alloc<IntVar>()
            val rc = out.usePinned { pinned ->
                es_layer_thumbnail(e, id, maxSide, pinned.addressOf(0).reinterpret(), w.ptr, h.ptr)
            }
            if (rc != EsquisseConstants.ES_OK || w.value <= 0 || h.value <= 0) return@memScoped null
            val byteLen = min(out.size, w.value * h.value * 4)
            IosRgbaImage(w.value, h.value, out.copyOf(byteLen))
        }
    }

    fun layerCopyGroup(ids: IntArray, name: String, opacity: Float = 1f, blendMode: Int = EsquisseConstants.BLEND_NORMAL): Int =
        withEngine { e ->
            if (ids.isEmpty()) return@withEngine EsquisseConstants.ES_ERR_ARGUMENT
            ids.usePinned { pinned ->
                es_layer_copy_group_with_props(e, pinned.addressOf(0), ids.size, name, opacity, blendMode)
            }
        }

    fun layerDuplicate(id: Int): Int = withEngine { es_layer_duplicate(it, id) }

    fun layerMergeDown(id: Int): Int = withEngine { es_layer_merge_down(it, id) }

    fun setReferenceLayer(id: Int): Int = withEngine { es_set_reference_layer(it, id) }

    fun layerClear(id: Int): Int = withEngine { es_layer_clear(it, id) }

    fun layerFlip(id: Int, horizontal: Boolean): Int =
        withEngine { es_layer_flip(it, id, if (horizontal) 1 else 0) }

    fun layerSetOpacityPreview(layerId: Int, opacity: Float): Int =
        withEngine { es_layer_set_opacity_preview(it, layerId.toUInt(), opacity) }

    fun setLimits(maxGroupDepth: Int, maxLayers: Int): Int = withEngine { e ->
        memScoped {
            val lim = alloc<es_limits>().apply {
                max_group_depth = maxGroupDepth.coerceAtLeast(1).toUInt()
                max_layers = maxLayers.coerceAtLeast(1).toUInt()
            }
            es_set_limits(e, lim.ptr)
        }
    }

    fun groupAdd(parentId: Int, indexInParent: Int): Int =
        withEngine { es_group_add(it, parentId, indexInParent) }

    fun groupWrap(ids: IntArray): Int = withEngine { e ->
        if (ids.isEmpty()) return@withEngine EsquisseConstants.ES_ERR_ARGUMENT
        ids.usePinned { pinned ->
            es_group_wrap(e, pinned.addressOf(0), ids.size)
        }
    }

    fun layerReparent(id: Int, newParentId: Int, indexInParent: Int): Int =
        withEngine { es_layer_reparent(it, id, newParentId, indexInParent) }

    fun groupUngroup(groupId: Int): Int = withEngine { es_group_ungroup(it, groupId) }

    fun groupRemove(groupId: Int): Int = withEngine { es_group_remove(it, groupId) }

    fun groupFlatten(groupId: Int): Int = withEngine { es_group_flatten(it, groupId) }

    fun groupSetExpanded(id: Int, expanded: Boolean): Int =
        withEngine { es_group_set_expanded(it, id, if (expanded) 1 else 0) }

    // ---- Masques de fusion 8 bits ----

    fun editTargetSet(target: Int): Int = withEngine { es_edit_target_set(it, target) }

    fun editTargetGet(): Int = withEngine { es_edit_target_get(it) }

    fun editTargetSetNode(nodeId: Int): Int = withEngine { es_edit_target_set_node(it, nodeId) }

    fun maskAdd(nodeId: Int, mode: Int): Int = withEngine { es_layer_mask_add(it, nodeId, mode) }

    fun maskRemove(nodeId: Int, apply: Boolean): Int =
        withEngine { es_layer_mask_remove(it, nodeId, if (apply) 1 else 0) }

    fun maskInvert(nodeId: Int): Int = withEngine { es_layer_mask_invert(it, nodeId) }

    fun maskSetEnabled(nodeId: Int, enabled: Boolean): Int =
        withEngine { es_layer_mask_set_enabled(it, nodeId, if (enabled) 1 else 0) }

    fun maskInfo(nodeId: Int): IosMaskInfo? {
        val e = engine ?: return null
        return memScoped {
            val info = alloc<es_mask_info>().apply {
                struct_size = sizeOf<es_mask_info>().toUInt()
            }
            if (es_layer_mask_info(e, nodeId, info.ptr) != EsquisseConstants.ES_OK) return@memScoped null
            IosMaskInfo(
                present = info.present != 0,
                enabled = info.enabled != 0,
                defaultValue = info.default_value,
                tiles = info.tiles.toInt(),
            )
        }
    }

    fun maskThumbnail(nodeId: Int, maxSide: Int): IosRgbaImage? {
        val e = engine ?: return null
        if (maxSide <= 0) return null
        val out = ByteArray(maxSide * maxSide)
        return memScoped {
            val w = alloc<IntVar>()
            val h = alloc<IntVar>()
            val rc = out.usePinned { pinned ->
                es_layer_mask_thumbnail(e, nodeId, maxSide, pinned.addressOf(0).reinterpret(), w.ptr, h.ptr)
            }
            if (rc != EsquisseConstants.ES_OK || w.value <= 0 || h.value <= 0) return@memScoped null
            val byteLen = min(out.size, w.value * h.value)
            IosRgbaImage(w.value, h.value, out.copyOf(byteLen))
        }
    }

    // ---- Trait, dynamique, peinture humide, pointe bitmap ----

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
    ): Int = withEngine { e ->
        require(viewScreenToCanvas.size >= 9)
        memScoped {
            val first = allocSample(sx, sy, tMs, pressure, touchMajor, tilt, orientation)
            viewScreenToCanvas.usePinned { mat ->
                es_stroke_begin(
                    e,
                    brush,
                    baseRadius,
                    colorArgb.toUInt(),
                    opacity,
                    seed.toULong(),
                    mat.addressOf(0),
                    first.ptr,
                )
            }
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
    ): Int = withEngine { e ->
        require(viewScreenToCanvas.size >= 9)
        memScoped {
            val first = allocSample(sx, sy, tMs, pressure, touchMajor, tilt, orientation)
            val ov = allocOverrides(overrides)
            viewScreenToCanvas.usePinned { mat ->
                es_stroke_begin_custom(
                    e,
                    brush,
                    baseRadius,
                    colorArgb.toUInt(),
                    opacity,
                    seed.toULong(),
                    mat.addressOf(0),
                    first.ptr,
                    ov.ptr,
                )
            }
        }
    }

    fun strokeBeginWet(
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
        wetPickup: Float,
    ): Int = withEngine { e ->
        require(viewScreenToCanvas.size >= 9)
        memScoped {
            val first = allocSample(sx, sy, tMs, pressure, touchMajor, tilt, orientation)
            val ov = overrides?.let { allocOverrides(it) }
            viewScreenToCanvas.usePinned { mat ->
                es_stroke_begin_wet(
                    e,
                    brush,
                    baseRadius,
                    colorArgb.toUInt(),
                    opacity,
                    seed.toULong(),
                    mat.addressOf(0),
                    first.ptr,
                    ov?.ptr,
                    wetPickup,
                )
            }
        }
    }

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
        wetPickup: Float,
        dynamics: IosBrushDynamics?,
    ): Int = withEngine { e ->
        require(viewScreenToCanvas.size >= 9)
        memScoped {
            val first = allocSample(sx, sy, tMs, pressure, touchMajor, tilt, orientation)
            val ov = overrides?.let { allocOverrides(it) }
            val dyn = dynamics?.let { d ->
                alloc<es_brush_dynamics>().apply {
                    struct_size = sizeOf<es_brush_dynamics>().toUInt()
                    spacing_ratio = d.spacingRatio
                    angle_jitter = d.angleJitter
                    dwell_boost = d.dwellBoost
                    grain_anchor = d.grainAnchor
                    hue_jitter = d.hueJitter
                    sat_jitter = d.satJitter
                    light_jitter = d.lightJitter
                    opacity_jitter = d.opacityJitter
                    contour_noise = d.contourNoise
                    dual_tip_shape = d.dualTipShape
                    dual_tip_scale = d.dualTipScale
                    dual_tip_strength = d.dualTipStrength
                    pressure_gamma = d.pressureGamma
                    bitmap_tip_id = d.bitmapTipId
                }
            }
            viewScreenToCanvas.usePinned { mat ->
                es_stroke_begin_dynamics(
                    e,
                    brush,
                    baseRadius,
                    colorArgb.toUInt(),
                    opacity,
                    seed.toULong(),
                    mat.addressOf(0),
                    first.ptr,
                    ov?.ptr,
                    wetPickup,
                    dyn?.ptr,
                )
            }
        }
    }

    fun brushTipRegister(tipId: Int, alpha: ByteArray, w: Int, h: Int): Int = withEngine { e ->
        if (w <= 0 || h <= 0 || alpha.size < w * h) return@withEngine EsquisseConstants.ES_ERR_ARGUMENT
        alpha.usePinned { pinned ->
            es_brush_tip_register(e, tipId, pinned.addressOf(0).reinterpret(), w, h)
        }
    }

    override fun strokeAdd(buffer: RawSampleBuffer): Int = withEngine { e ->
        if (buffer.count <= 0) return@withEngine EsquisseConstants.ES_OK
        memScoped {
            val n = buffer.count
            val samples = allocArray<es_raw_sample>(n)
            val floats = buffer.floats
            val times = buffer.timestamps
            for (i in 0 until n) {
                val base = i * EsquisseConstants.SAMPLE_FLOAT_STRIDE
                samples[i].sx = floats[base + 0]
                samples[i].sy = floats[base + 1]
                samples[i].t_ms = times[i]
                samples[i].pressure = floats[base + 2]
                samples[i].touch_major = floats[base + 3]
                samples[i].tilt = floats[base + 4]
                samples[i].orientation = floats[base + 5]
            }
            es_stroke_add(e, samples, n)
        }
    }

    override fun strokeCancel(): Int = withEngine { es_stroke_cancel(it) }

    override fun strokeEnd(): Int = withEngine { es_stroke_end(it) }

    fun strokeConstrain(constrained: Boolean): Int =
        withEngine { es_stroke_constrain(it, if (constrained) 1 else 0) }

    fun strokeShapeState(): Int =
        engine?.let { es_stroke_shape_state(it) } ?: 0

    // ---- Historique, frise, annulation sélective & timelapse ----

    override fun undo(): Int = withEngine { es_undo(it) }

    override fun redo(): Int = withEngine { es_redo(it) }

    override fun historyState(): Int = withEngine { es_history_state(it) }

    fun historyCount(): Int = withEngine { es_history_count(it) }

    fun historyFork(step: Int, destDir: String): Int =
        withEngine { es_history_fork(it, step, destDir) }

    fun historyPreview(step: Int, maxSide: Int): IosRgbaImage? {
        val e = engine ?: return null
        if (maxSide <= 0) return null
        val out = ByteArray(maxSide * maxSide * 4)
        return memScoped {
            val w = alloc<IntVar>()
            val h = alloc<IntVar>()
            val rc = out.usePinned { pinned ->
                es_history_preview(e, step, maxSide, pinned.addressOf(0).reinterpret(), w.ptr, h.ptr)
            }
            if (rc != EsquisseConstants.ES_OK || w.value <= 0 || h.value <= 0) return@memScoped null
            val byteLen = min(out.size, w.value * h.value * 4)
            IosRgbaImage(w.value, h.value, out.copyOf(byteLen))
        }
    }

    fun historyPreviewEnd() {
        engine?.let { es_history_preview_end(it) }
    }

    fun historyMarkers(): List<HistoryMarker> {
        val e = engine ?: return emptyList()
        val total = es_history_markers(e, null, 0)
        if (total <= 0) return emptyList()
        return memScoped {
            val buf = allocArray<es_history_marker>(total)
            val written = es_history_markers(e, buf, total)
            buildList(written.coerceAtLeast(0)) {
                for (i in 0 until written) {
                    add(
                        HistoryMarker(
                            step = buf[i].step,
                            kind = buf[i].kind.toInt(),
                            layerId = buf[i].layer_id,
                        ),
                    )
                }
            }
        }
    }

    fun historyForkLayer(step: Int, layerId: Int): Int =
        withEngine { es_history_fork_layer(it, step, layerId) }

    fun historyStrokeAt(x: Float, y: Float, tolerance: Float): Int =
        withEngine { es_history_stroke_at(it, x, y, tolerance) }

    fun historyCanSelectiveUndo(step: Int): Boolean =
        withEngine { es_history_can_selective_undo(it, step) } == 1

    fun historySelectiveUndo(step: Int): Int =
        withEngine { es_history_selective_undo(it, step) }

    fun timelapseOpen(maxSide: Int, strokesPerFrame: Int): Int =
        withEngine { es_timelapse_open(it, maxSide, strokesPerFrame) }

    fun timelapseOpenRange(maxSide: Int, strokesPerFrame: Int, startStep: Int, endStep: Int): Int =
        withEngine { es_timelapse_open_range(it, maxSide, strokesPerFrame, startStep, endStep) }

    fun timelapseSetHiddenLayers(layerIds: IntArray): Int = withEngine { e ->
        if (layerIds.isEmpty()) {
            es_timelapse_set_hidden_layers(e, null, 0)
        } else {
            layerIds.usePinned { pinned ->
                es_timelapse_set_hidden_layers(e, pinned.addressOf(0), layerIds.size)
            }
        }
    }

    fun timelapseNext(outRgba: ByteArray, outDims: IntArray): Int = withEngine { e ->
        if (outRgba.isEmpty() || outDims.size < 2) return@withEngine EsquisseConstants.ES_ERR_ARGUMENT
        memScoped {
            val w = alloc<IntVar>()
            val h = alloc<IntVar>()
            val rc = outRgba.usePinned { pinned ->
                es_timelapse_next(e, pinned.addressOf(0).reinterpret(), w.ptr, h.ptr)
            }
            outDims[0] = w.value
            outDims[1] = h.value
            rc
        }
    }

    fun timelapseClose() {
        engine?.let { es_timelapse_close(it) }
    }

    // ---- Rendu ----

    override fun renderFront(
        viewCanvasToScreen: FloatArray,
        predicted: RawSampleBuffer?,
        tipOut: FloatArray?,
    ): Boolean {
        val e = engine ?: return false
        require(viewCanvasToScreen.size >= 9)
        return memScoped {
            val predCount = predicted?.count ?: 0
            val predPtr = if (predicted != null && predCount > 0) {
                allocArray<es_raw_sample>(predCount).also { arr ->
                    val floats = predicted.floats
                    val times = predicted.timestamps
                    for (i in 0 until predCount) {
                        val base = i * EsquisseConstants.SAMPLE_FLOAT_STRIDE
                        arr[i].sx = floats[base + 0]
                        arr[i].sy = floats[base + 1]
                        arr[i].t_ms = times[i]
                        arr[i].pressure = floats[base + 2]
                        arr[i].touch_major = floats[base + 3]
                        arr[i].tilt = floats[base + 4]
                        arr[i].orientation = floats[base + 5]
                    }
                }
            } else {
                null
            }
            val tipBuf = allocArray<FloatVar>(2)
            val hasTip = viewCanvasToScreen.usePinned { mat ->
                es_render_front_with_tip(e, mat.addressOf(0), predPtr, predCount, tipBuf)
            }
            if (hasTip != 0 && tipOut != null && tipOut.size >= 2) {
                tipOut[0] = tipBuf[0]
                tipOut[1] = tipBuf[1]
            }
            hasTip != 0
        }
    }

    override fun renderFull(viewCanvasToScreen: FloatArray) {
        val e = engine ?: return
        require(viewCanvasToScreen.size >= 9)
        viewCanvasToScreen.usePinned { mat ->
            es_render_full(e, mat.addressOf(0))
        }
    }

    override fun trim(level: Int) {
        val e = engine ?: return
        es_trim(e, level)
        backend?.let { es_metal_backend_release_memory(it) }
    }

    // ---- Lecture calques & arbre ----

    override fun layerCount(): Int = withEngine { es_layer_count(it) }

    override fun layerGet(index: Int): EngineLayer? {
        val e = engine ?: return null
        return memScoped {
            val info = alloc<es_layer_info>()
            if (es_layer_get(e, index, info.ptr) != EsquisseConstants.ES_OK) return@memScoped null
            val hasMask = es_layer_has_mask(e, info.id) > 0
            EngineLayer(
                id = info.id,
                name = info.name.toKString(),
                opacity = info.opacity,
                blendMode = info.blend_mode,
                visible = info.visible != 0,
                alphaLock = info.alpha_lock != 0,
                clip = info.clip != 0,
                hasMask = hasMask,
            )
        }
    }

    override fun layers(): List<EngineLayer> {
        val n = layerCount()
        if (n <= 0) return emptyList()
        return buildList(n) {
            for (i in 0 until n) {
                layerGet(i)?.let(::add)
            }
        }
    }

    override fun nodeCount(): Int = withEngine { es_node_count(it) }

    override fun nodeGet(index: Int): EngineNode? {
        val e = engine ?: return null
        return memScoped {
            val info = alloc<es_node_info>().apply {
                struct_size = sizeOf<es_node_info>().toUInt()
            }
            if (es_node_get(e, index, info.ptr) != EsquisseConstants.ES_OK) return@memScoped null
            EngineNode(
                id = info.id,
                name = info.name.toKString(),
                isGroup = info.kind == EsquisseConstants.NODE_GROUP,
                parentId = info.parent_id,
                depth = info.depth,
                expanded = info.expanded != 0,
                opacity = info.opacity,
                blendMode = info.blend_mode,
                visible = info.visible != 0,
                alphaLock = info.alpha_lock != 0,
                clip = info.clip != 0,
                hasMask = info.has_mask != 0,
                maskEnabled = info.mask_enabled != 0,
                maskDefault = info.mask_default,
                isVector = info.kind == EsquisseConstants.NODE_VECTOR,
            )
        }
    }

    override fun nodes(): List<EngineNode> {
        val n = nodeCount()
        if (n <= 0) return emptyList()
        return buildList(n) {
            for (i in 0 until n) {
                nodeGet(i)?.let(::add)
            }
        }
    }

    // ---- Options, guides, aimantation, clonage, motif sans couture ----

    override fun setSymmetry(mode: Int, cx: Float, cy: Float, radialCount: Int): Int =
        withEngine { es_set_symmetry(it, mode, cx, cy, radialCount) }

    override fun setInputOptions(stringPullDp: Float, quickShape: Boolean): Int =
        withEngine { es_set_input_options(it, stringPullDp, if (quickShape) 1 else 0) }

    override fun setShading(on: Boolean, tiltRad: Float): Int =
        withEngine { es_set_shading(it, if (on) 1 else 0, tiltRad) }

    fun setStabilization(amount: Float): Int =
        withEngine { es_set_stabilization(it, amount) }

    override fun setPresentOptions(
        paperArgb: Int,
        paperGrain: Float,
        grayscale: Boolean,
        grid: Int,
        gridSpacing: Float,
        gridColorArgb: Int,
        negative: Boolean,
    ): Int = withEngine {
        es_set_present_options(
            it,
            paperArgb.toUInt(),
            paperGrain,
            PresentFlags.of(grayscale, negative),
            grid,
            gridSpacing,
            gridColorArgb.toUInt(),
        )
    }

    fun setGridSnap(enabled: Boolean, gridType: Int, spacingPx: Float): Int =
        withEngine { es_set_grid_snap(it, if (enabled) 1 else 0, gridType, spacingPx) }

    fun setPerspectiveGuides(vpCount: Int, vpXy: FloatArray, snap: Boolean): Int = withEngine { e ->
        if (vpXy.isEmpty() || vpCount <= 0) {
            es_set_perspective_guides(e, 0, null, if (snap) 1 else 0)
        } else {
            vpXy.usePinned { pinned ->
                es_set_perspective_guides(e, vpCount, pinned.addressOf(0), if (snap) 1 else 0)
            }
        }
    }

    fun setShapeGuide(
        type: Int,
        cx: Float,
        cy: Float,
        rx: Float,
        ry: Float,
        angleDeg: Float,
        snap: Boolean,
    ): Int = withEngine { es_set_shape_guide(it, type, cx, cy, rx, ry, angleDeg, if (snap) 1 else 0) }

    /** [layerId] : `-1` = calque actif, `0` = image composée (sans papier), `> 0` = calque précis. */
    fun cloneSetSource(srcX: Float, srcY: Float, layerId: Int, aligned: Boolean): Int =
        withEngine { es_clone_set_source(it, srcX, srcY, layerId, if (aligned) 1 else 0) }

    fun cloneClearSource(): Int = withEngine { es_clone_clear_source(it) }

    /** [mode] : `0` = désactivé, `1` = X+Y, `2` = X seul, `3` = Y seul. */
    fun setTileablePreview(mode: Int): Int =
        withEngine { es_set_tileable_preview(it, mode) }

    // ---- Pipette, loupe, remplissage & dégradés ----

    override fun pickColor(cx: Float, cy: Float): Long {
        val e = engine ?: return EsquisseConstants.ES_ERR_STATE.toLong()
        return memScoped {
            val out = alloc<UIntVar>()
            val rc = es_pick_color(e, cx, cy, out.ptr)
            if (rc == EsquisseConstants.ES_OK) out.value.toLong() else rc.toLong()
        }
    }

    fun pickColorLayer(cx: Float, cy: Float, layerId: Int = -1): Long {
        val e = engine ?: return EsquisseConstants.ES_ERR_STATE.toLong()
        return memScoped {
            val out = alloc<UIntVar>()
            val rc = es_pick_color_layer(e, cx, cy, layerId, out.ptr)
            if (rc == EsquisseConstants.ES_OK) out.value.toLong() else rc.toLong()
        }
    }

    fun readCompositePatch(x: Int, y: Int, w: Int, h: Int, outRgba: ByteArray): Int = withEngine { e ->
        if (w <= 0 || h <= 0 || outRgba.size < w * h * 4) return@withEngine EsquisseConstants.ES_ERR_ARGUMENT
        outRgba.usePinned { pinned ->
            es_read_composite_patch(e, x, y, w, h, pinned.addressOf(0).reinterpret())
        }
    }

    override fun fill(
        cx: Float,
        cy: Float,
        argb: Int,
        tolerance: Float,
        gapPx: Int,
        referenceAll: Boolean,
    ): Int = withEngine {
        es_fill(it, cx, cy, argb.toUInt(), tolerance, gapPx, if (referenceAll) 1 else 0)
    }

    fun fillGradient(
        x0: Float,
        y0: Float,
        x1: Float,
        y1: Float,
        color0Argb: Int,
        color1Argb: Int,
        type: Int,
    ): Int = withEngine { es_fill_gradient(it, x0, y0, x1, y1, color0Argb.toUInt(), color1Argb.toUInt(), type) }

    fun fillPattern(patternId: Int, scale: Float, angleDeg: Float, argb: Int): Int =
        withEngine { es_fill_pattern(it, patternId, scale, angleDeg, argb.toUInt()) }

    // ---- Réglages v1 / v2 & calques de réglage ----

    fun adjustCommit(
        hueDeg: Float,
        saturation: Float,
        lightness: Float,
        contrast: Float,
        blurPx: Float,
    ): Int = withEngine { e ->
        memScoped {
            val adj = alloc<es_adjust>().apply {
                hue_deg = hueDeg
                this.saturation = saturation
                this.lightness = lightness
                this.contrast = contrast
                blur_px = blurPx
            }
            es_adjust_commit(e, adj.ptr)
        }
    }

    fun adjustPreview(adjust: IosAdjustV2?): Int = withEngine { e ->
        if (adjust == null) {
            es_adjust_preview(e, null)
        } else {
            memScoped {
                val nativeAdj = allocAdjustV2(adjust)
                es_adjust_preview(e, nativeAdj.ptr)
            }
        }
    }

    fun adjustV2Commit(adjust: IosAdjustV2): Int = withEngine { e ->
        memScoped {
            val nativeAdj = allocAdjustV2(adjust)
            es_adjust_v2_commit(e, nativeAdj.ptr)
        }
    }

    fun adjustLayerAdd(parentId: Int, indexInParent: Int, adjust: IosAdjustV2): Int = withEngine { e ->
        memScoped {
            val nativeAdj = allocAdjustV2(adjust)
            es_adjust_layer_add(e, parentId, indexInParent, nativeAdj.ptr)
        }
    }

    fun adjustLayerSet(id: Int, adjust: IosAdjustV2): Int = withEngine { e ->
        memScoped {
            val nativeAdj = allocAdjustV2(adjust)
            es_adjust_layer_set(e, id, nativeAdj.ptr)
        }
    }

    fun adjustLayerGet(id: Int): IosAdjustV2? {
        val e = engine ?: return null
        return memScoped {
            val nativeAdj = alloc<es_adjust_v2>().apply {
                struct_size = sizeOf<es_adjust_v2>().toUInt()
            }
            if (es_adjust_layer_get(e, id, nativeAdj.ptr) != EsquisseConstants.ES_OK) return@memScoped null
            readAdjustV2(nativeAdj)
        }
    }

    // ---- Sélection, transformation, fluidité & voile ----

    fun selectionLasso(xy: FloatArray, nPoints: Int, mode: Int): Int = withEngine { e ->
        if (nPoints < 3 || xy.size < nPoints * 2) return@withEngine EsquisseConstants.ES_ERR_ARGUMENT
        xy.usePinned { pinned ->
            es_selection_lasso(e, pinned.addressOf(0), nPoints, mode)
        }
    }

    fun selectionMagicWand(
        cx: Float,
        cy: Float,
        tolerance: Float,
        gapPx: Int,
        referenceAll: Boolean,
        mode: Int,
    ): Int = withEngine {
        es_selection_magic_wand(it, cx, cy, tolerance, gapPx, if (referenceAll) 1 else 0, mode)
    }

    fun selectionFeather(radiusPx: Float): Int = withEngine { es_selection_feather(it, radiusPx) }

    fun selectionExpand(deltaPx: Float): Int = withEngine { es_selection_expand(it, deltaPx) }

    fun selectionAll(): Int = withEngine { es_selection_all(it) }

    fun selectionInvert(): Int = withEngine { es_selection_invert(it) }

    fun selectionClear(): Int = withEngine { es_selection_clear(it) }

    fun selectionBounds(outXywh: FloatArray): Boolean {
        val e = engine ?: return false
        require(outXywh.size >= 4)
        return outXywh.usePinned { pinned ->
            es_selection_bounds(e, pinned.addressOf(0))
        } == 1
    }

    fun selectionErase(): Int = withEngine { es_selection_erase(it) }

    fun selectionToNewLayer(cut: Boolean): Int =
        withEngine { es_selection_to_new_layer(it, if (cut) 1 else 0) }

    fun selectionSetVeil(alpha: Float): Int = withEngine { es_selection_set_veil(it, alpha) }

    fun transformBegin(): Int = withEngine { es_transform_begin(it) }

    fun transformUpdate(m: FloatArray): Int = withEngine { e ->
        require(m.size >= 6)
        m.usePinned { pinned ->
            es_transform_update(e, pinned.addressOf(0))
        }
    }

    fun transformUpdateMesh(xy18: FloatArray): Int = withEngine { e ->
        require(xy18.size >= 18)
        xy18.usePinned { pinned ->
            es_transform_update_mesh(e, pinned.addressOf(0))
        }
    }

    fun transformCommit(): Int = withEngine { es_transform_commit(it) }

    fun transformCancel(): Int = withEngine { es_transform_cancel(it) }

    fun transformActive(): Boolean = withEngine { es_transform_active(it) } == 1

    fun liquifyBeginSession(): Int = withEngine { es_liquify_begin_session(it) }

    fun liquifyEndSession(): Int = withEngine { es_liquify_end_session(it) }

    /** [mode] : `0`=pousser, `1`=gonfler, `2`=contracter, `3`=tourbillon, `4`=restaurer. */
    fun liquifyStroke(mode: Int, radiusPx: Float, strength: Float, xy: FloatArray, nPoints: Int): Int =
        withEngine { e ->
            if (nPoints <= 0 || xy.size < nPoints * 2) return@withEngine EsquisseConstants.ES_ERR_ARGUMENT
            xy.usePinned { pinned ->
                es_liquify_stroke(e, mode, radiusPx, strength, pinned.addressOf(0), nPoints)
            }
        }

    // ---- Opérations sur la toile ----

    fun canvasCrop(x: Int, y: Int, width: Int, height: Int): Int =
        withEngine { es_canvas_crop(it, x, y, width, height) }

    fun canvasResize(newWidth: Int, newHeight: Int, anchor: Int, resample: Boolean): Int =
        withEngine { es_canvas_resize(it, newWidth, newHeight, anchor, if (resample) 1 else 0) }

    fun canvasTransform(op: Int): Int = withEngine { es_canvas_transform(it, op) }

    // ---- Texte & calques texte ----

    fun renderText(
        fontTtf: ByteArray,
        text: String,
        x: Float,
        y: Float,
        fontPx: Float,
        argb: Int,
        align: Int,
        angleDeg: Float = 0f,
    ): Int = withEngine { e ->
        if (fontTtf.isEmpty()) return@withEngine EsquisseConstants.ES_ERR_ARGUMENT
        fontTtf.usePinned { pinned ->
            es_render_text(
                e,
                pinned.addressOf(0).reinterpret(),
                fontTtf.size.toUInt(),
                text,
                x,
                y,
                fontPx,
                argb.toUInt(),
                align,
                angleDeg,
            )
        }
    }

    fun textLayerAdd(parentId: Int, indexInParent: Int, info: IosTextLayerInfo): Int = withEngine { e ->
        memScoped {
            val nativeInfo = allocTextLayerInfo(info)
            es_text_layer_add(e, parentId, indexInParent, nativeInfo.ptr)
        }
    }

    fun textLayerUpdate(id: Int, info: IosTextLayerInfo): Int = withEngine { e ->
        memScoped {
            val nativeInfo = allocTextLayerInfo(info)
            es_text_layer_update(e, id, nativeInfo.ptr)
        }
    }

    fun textLayerGet(id: Int): IosTextLayerInfo? {
        val e = engine ?: return null
        return memScoped {
            val nativeInfo = alloc<es_text_layer_info>().apply {
                struct_size = sizeOf<es_text_layer_info>().toUInt()
            }
            if (es_text_layer_get(e, id, nativeInfo.ptr) != EsquisseConstants.ES_OK) return@memScoped null
            IosTextLayerInfo(
                x = nativeInfo.x,
                y = nativeInfo.y,
                fontPx = nativeInfo.font_px,
                angleDeg = nativeInfo.angle_deg,
                argb = nativeInfo.argb.toInt(),
                align = nativeInfo.align,
                fontId = nativeInfo.font_id.toKString(),
                text = nativeInfo.utf8_text.toKString(),
                letterSpacing = nativeInfo.letter_spacing,
            )
        }
    }

    // ---- Import / Export / Hors écran / Animation ----

    fun importImage(rgba: ByteArray, w: Int, h: Int, mode: Int): Int = withEngine { e ->
        if (w <= 0 || h <= 0 || rgba.size < w * h * 4) return@withEngine EsquisseConstants.ES_ERR_ARGUMENT
        rgba.usePinned { pinned ->
            es_import_image(e, pinned.addressOf(0).reinterpret(), w, h, mode)
        }
    }

    fun exportOra(path: String): Int = withEngine { es_export_ora(it, path) }

    fun exportPsd(path: String): Int = withEngine { es_export_psd(it, path) }

    fun exportPng(path: String, withPaper: Boolean): Int =
        withEngine { es_export_png(it, path, if (withPaper) 1 else 0) }

    fun exportJpg(path: String, quality: Int): Int =
        withEngine { es_export_jpg(it, path, quality) }

    fun vectorLayerAdd(parentId: Int, indexInParent: Int): Int =
        withEngine { es_vector_layer_add(it, parentId, indexInParent) }

    fun vectorPathCount(layerId: Int): Int =
        withEngine { es_vector_path_count(it, layerId) }

    fun vectorLayerRasterize(layerId: Int): Int =
        withEngine { es_vector_layer_rasterize(it, layerId) }

    fun exportSvg(path: String, flags: Int): Int =
        withEngine { es_export_svg(it, path, flags) }

    fun importSvgLayer(path: String): Int =
        withEngine { es_import_svg_layer(it, path) }

    fun exportBand(scale: Float, y0: Int, h: Int, outRgba: ByteArray): Int = withEngine { e ->
        if (h <= 0 || outRgba.isEmpty()) return@withEngine EsquisseConstants.ES_ERR_ARGUMENT
        outRgba.usePinned { pinned ->
            es_export_band(e, scale, y0, h, pinned.addressOf(0).reinterpret())
        }
    }

    fun renderThumbnail(maxSide: Int): IosRgbaImage? {
        val e = engine ?: return null
        if (maxSide <= 0) return null
        val out = ByteArray(maxSide * maxSide * 4)
        return memScoped {
            val w = alloc<IntVar>()
            val h = alloc<IntVar>()
            val rc = out.usePinned { pinned ->
                es_render_thumbnail(e, maxSide, pinned.addressOf(0).reinterpret(), w.ptr, h.ptr)
            }
            if (rc != EsquisseConstants.ES_OK || w.value <= 0 || h.value <= 0) return@memScoped null
            val byteLen = min(out.size, w.value * h.value * 4)
            IosRgbaImage(w.value, h.value, out.copyOf(byteLen))
        }
    }

    fun setAnimationOptions(opt: IosAnimationOptions): Int = withEngine { e ->
        memScoped {
            val nativeOpt = alloc<es_animation_options>().apply {
                animation_mode = if (opt.enabled) 1 else 0
                active_frame_layer = opt.activeFrameLayer
                prev_frame_layer = opt.prevFrameLayer
                next_frame_layer = opt.nextFrameLayer
                onion_prev_alpha = opt.onionPrevAlpha
                onion_next_alpha = opt.onionNextAlpha
                bg_layer_id = opt.bgLayerId
            }
            es_set_animation_options(e, nativeOpt.ptr)
        }
    }

    fun renderAnimationFrame(frameId: Int, bgLayerId: Int, maxSide: Int): IosRgbaImage? {
        val e = engine ?: return null
        if (maxSide <= 0) return null
        val out = ByteArray(maxSide * maxSide * 4)
        return memScoped {
            val w = alloc<IntVar>()
            val h = alloc<IntVar>()
            val rc = out.usePinned { pinned ->
                es_render_animation_frame(e, frameId, bgLayerId, maxSide, pinned.addressOf(0).reinterpret(), w.ptr, h.ptr)
            }
            if (rc != EsquisseConstants.ES_OK || w.value <= 0 || h.value <= 0) return@memScoped null
            val byteLen = min(out.size, w.value * h.value * 4)
            IosRgbaImage(w.value, h.value, out.copyOf(byteLen))
        }
    }

    fun exportAnimationGif(
        path: String,
        maxSide: Int,
        frameLayerIds: IntArray,
        bgLayerId: Int,
        fps: Int,
    ): Int = withEngine { e ->
        if (frameLayerIds.isEmpty()) return@withEngine EsquisseConstants.ES_ERR_ARGUMENT
        frameLayerIds.usePinned { pinned ->
            es_export_animation_gif(e, path, maxSide, pinned.addressOf(0), frameLayerIds.size, bgLayerId, fps)
        }
    }

    fun exportAnimationGifTimed(
        path: String,
        maxSide: Int,
        frameLayerIds: IntArray,
        frameHolds: IntArray,
        bgLayerId: Int,
        fps: Int,
    ): Int = withEngine { e ->
        if (frameLayerIds.isEmpty() || frameHolds.size != frameLayerIds.size) {
            return@withEngine EsquisseConstants.ES_ERR_ARGUMENT
        }
        frameLayerIds.usePinned { idsPinned ->
            frameHolds.usePinned { holdsPinned ->
                es_export_animation_gif_timed(
                    e,
                    path,
                    maxSide,
                    idsPinned.addressOf(0),
                    holdsPinned.addressOf(0),
                    frameLayerIds.size,
                    bgLayerId,
                    fps,
                )
            }
        }
    }

    override fun destroy() {
        engine?.let { es_engine_destroy(it) }
        engine = null
        backend?.let { es_metal_backend_destroy(it) }
        backend = null
    }

    // ---- Assistants d'allocation cinterop ----

    private inline fun withEngine(block: (CPointer<es_engine>) -> Int): Int {
        val e = engine ?: return EsquisseConstants.ES_ERR_STATE
        return block(e)
    }

    private inline fun <T> withEngineOrNull(block: (CPointer<es_engine>) -> T?): T? {
        val e = engine ?: return null
        return block(e)
    }

    private fun kotlinx.cinterop.MemScope.allocSample(
        sx: Float,
        sy: Float,
        tMs: Double,
        pressure: Float,
        touchMajor: Float,
        tilt: Float,
        orientation: Float,
    ): es_raw_sample = alloc<es_raw_sample>().apply {
        this.sx = sx
        this.sy = sy
        this.t_ms = tMs
        this.pressure = pressure
        this.touch_major = touchMajor
        this.tilt = tilt
        this.orientation = orientation
    }

    private fun kotlinx.cinterop.MemScope.allocOverrides(overrides: BrushOverrides): es_brush_overrides =
        alloc<es_brush_overrides>().apply {
            grain_strength = overrides.grainStrength
            hardness = overrides.hardness
            speed_sensitivity = overrides.speedSensitivity
            start_style = overrides.startStyle
            end_style = overrides.endStyle
            scatter = overrides.scatter
            tilt_response = overrides.tiltResponse
            fixed_aspect = overrides.fixedAspect
            tip_shape = overrides.tipShape
            wetness = -1f // réglage de la brosse : wetPickup n'agit que sur une zone encore humide
        }

    private fun kotlinx.cinterop.MemScope.allocAdjustV2(a: IosAdjustV2): es_adjust_v2 =
        alloc<es_adjust_v2>().apply {
            struct_size = sizeOf<es_adjust_v2>().toUInt()
            hue_deg = a.hueDeg
            saturation = a.saturation
            lightness = a.lightness
            contrast = a.contrast
            blur_px = a.blurPx
            copyLutTo(a.curvesLuma, curves_luma)
            copyLutTo(a.curvesR, curves_r)
            copyLutTo(a.curvesG, curves_g)
            copyLutTo(a.curvesB, curves_b)
            for (i in 0 until 3) {
                bal_shadows[i] = if (i < a.balShadows.size) a.balShadows[i] else 0f
                bal_midtones[i] = if (i < a.balMidtones.size) a.balMidtones[i] else 0f
                bal_highlights[i] = if (i < a.balHighlights.size) a.balHighlights[i] else 0f
            }
            gradient_map_enabled = if (a.gradientMapEnabled) 1 else 0
            grad_color0 = a.gradColor0.toUInt()
            grad_color1 = a.gradColor1.toUInt()
            motion_blur_px = a.motionBlurPx
            motion_angle_deg = a.motionAngleDeg
            radial_blur_px = a.radialBlurPx
            radial_cx = a.radialCx
            radial_cy = a.radialCy
            sharpen_amount = a.sharpenAmount
            grain_amount = a.grainAmount
            halftone_px = a.halftonePx
        }

    private fun readAdjustV2(src: es_adjust_v2): IosAdjustV2 = IosAdjustV2(
        hueDeg = src.hue_deg,
        saturation = src.saturation,
        lightness = src.lightness,
        contrast = src.contrast,
        blurPx = src.blur_px,
        curvesLuma = readLutFrom(src.curves_luma),
        curvesR = readLutFrom(src.curves_r),
        curvesG = readLutFrom(src.curves_g),
        curvesB = readLutFrom(src.curves_b),
        balShadows = FloatArray(3) { src.bal_shadows[it] },
        balMidtones = FloatArray(3) { src.bal_midtones[it] },
        balHighlights = FloatArray(3) { src.bal_highlights[it] },
        gradientMapEnabled = src.gradient_map_enabled != 0,
        gradColor0 = src.grad_color0.toInt(),
        gradColor1 = src.grad_color1.toInt(),
        motionBlurPx = src.motion_blur_px,
        motionAngleDeg = src.motion_angle_deg,
        radialBlurPx = src.radial_blur_px,
        radialCx = src.radial_cx,
        radialCy = src.radial_cy,
        sharpenAmount = src.sharpen_amount,
        grainAmount = src.grain_amount,
        halftonePx = src.halftone_px,
    )

    private fun kotlinx.cinterop.MemScope.allocTextLayerInfo(info: IosTextLayerInfo): es_text_layer_info =
        alloc<es_text_layer_info>().apply {
            struct_size = sizeOf<es_text_layer_info>().toUInt()
            x = info.x
            y = info.y
            font_px = info.fontPx
            angle_deg = info.angleDeg
            argb = info.argb.toUInt()
            align = info.align
            writeUtf8To(info.fontId, font_id, 64)
            writeUtf8To(info.text, utf8_text, 1024)
            letter_spacing = info.letterSpacing
        }

    fun provenanceSetStrokeInputMeta(
        inputSourceFlags: Int,
        monoDurationMs: Int = 0,
        interStrokePauseMs: Int = 0,
    ): Int = withEngine { e ->
        es_provenance_set_stroke_input_meta(
            e,
            inputSourceFlags.toUByte(),
            monoDurationMs.toUInt(),
            interStrokePauseMs.toUInt(),
        )
    }

    fun provenanceRecordSession(
        event: Int,
        activeSessionMs: ULong,
        wallUtcEpochS: Long,
        engineVersion: String?,
        platform: String?,
    ): Int = withEngine { e ->
        es_provenance_record_session(e, event, activeSessionMs, wallUtcEpochS, engineVersion, platform)
    }

    fun provenanceGetSummary(): IosProvenanceSummary? = withEngineOrNull { e ->
        memScoped {
            val s = alloc<es_provenance_summary>().apply {
                struct_size = sizeOf<es_provenance_summary>().toUInt()
            }
            if (es_provenance_get_summary(e, s.ptr) != EsquisseConstants.ES_OK) return@memScoped null
            IosProvenanceSummary(
                state = s.state,
                genesisMode = s.genesis_mode,
                documentId = s.document_id.toKString(),
                initialStateSha256 = ByteArray(32) { s.initial_state_sha256[it].toByte() },
                chainHeadSha256 = ByteArray(32) { s.chain_head_sha256[it].toByte() },
                lastSeq = s.last_seq,
                recordCount = s.record_count,
                createdUtcEpochS = s.created_utc_epoch_s,
                sessionCount = s.session_count,
                activeDrawDurationMs = s.active_draw_duration_ms,
                strokeCount = s.stroke_count,
                cancelledStrokeCount = s.cancelled_stroke_count,
                totalSampleCount = s.total_sample_count,
                undoCount = s.undo_count,
                redoCount = s.redo_count,
                fillCount = s.fill_count,
                transformCount = s.transform_count,
                adjustCount = s.adjust_count,
                strokesByInput = List(5) { s.strokes_by_input[it] },
                samplesWithHardwarePressure = s.samples_with_hardware_pressure,
                samplesWithTilt = s.samples_with_tilt,
                osVerifiedEventCount = s.os_verified_event_count,
                accessibilityGeneratedCount = s.accessibility_generated_count,
                obscuredWindowCount = s.obscured_window_count,
                pressureMeanMilli = s.pressure_mean_milli,
                pressureStddevMilli = s.pressure_stddev_milli,
                speedMeanPxS = s.speed_mean_px_s,
                speedStddevPxS = s.speed_stddev_px_s,
                pauseP50Ms = s.pause_p50_ms,
                pauseP90Ms = s.pause_p90_ms,
                cancelledRateBps = s.cancelled_rate_bps,
                importRecordCount = s.import_record_count,
                selectiveUndoCount = s.selective_undo_count,
                forkLayerCount = s.fork_layer_count,
                textRecordCount = s.text_record_count,
            )
        }
    }

    fun provenancePrepareManifest(params: IosProvenanceManifestParams): ByteArray? = withEngineOrNull { e ->
        memScoped {
            val p = alloc<es_provenance_manifest_params>().apply {
                struct_size = sizeOf<es_provenance_manifest_params>().toUInt()
                engine_version = params.engineVersion?.cstr?.ptr
                platform = params.platform?.cstr?.ptr
                with_paper = if (params.withPaper) 1 else 0
                paper_texture_code = params.paperTextureCode
                for (i in 0 until min(32, params.canonicalPixelsSha256.size)) {
                    canonical_pixels_sha256[i] = params.canonicalPixelsSha256[i].toUByte()
                }
                phash_64 = params.phash64
                dhash_64 = params.dhash64
                artifact_format = params.artifactFormat.cstr?.ptr
                for (i in 0 until min(32, params.artifactSha256.size)) {
                    artifact_sha256[i] = params.artifactSha256[i].toUByte()
                }
                if (params.oraEntriesSha256 != null && params.oraEntriesSha256.size == 32) {
                    has_ora_entries = 1
                    for (i in 0 until 32) {
                        ora_entries_sha256[i] = params.oraEntriesSha256[i].toUByte()
                    }
                }
                sealed_utc_epoch_s = params.sealedUtcEpochS
            }
            val lenVar = alloc<ULongVar>()
            val rcSize = es_provenance_prepare_manifest(e, p.ptr, null, 0uL, lenVar.ptr)
            if (rcSize != EsquisseConstants.ES_OK || lenVar.value == 0uL) return@memScoped null
            val size = lenVar.value.toInt()
            val buf = allocArray<UByteVar>(size)
            val rc = es_provenance_prepare_manifest(e, p.ptr, buf, size.toULong(), lenVar.ptr)
            if (rc != EsquisseConstants.ES_OK) return@memScoped null
            ByteArray(lenVar.value.toInt()) { buf[it].toByte() }
        }
    }

    fun exportPngWithProvenance(
        path: String,
        withPaper: Boolean,
        paperTextureCode: Int,
        embedXmp: Boolean,
        sealedUtcEpochS: Long,
        engineVersion: String?,
        platform: String?,
        signer: (ByteArray) -> ByteArray?,
    ): Int = exportWithProvenance(
        path = path,
        isOra = false,
        withPaper = withPaper,
        paperTextureCode = paperTextureCode,
        embedXmp = embedXmp,
        sealedUtcEpochS = sealedUtcEpochS,
        engineVersion = engineVersion,
        platform = platform,
        signer = signer,
    )

    fun exportOraWithProvenance(
        path: String,
        withPaper: Boolean,
        paperTextureCode: Int,
        sealedUtcEpochS: Long,
        engineVersion: String?,
        platform: String?,
        signer: (ByteArray) -> ByteArray?,
    ): Int = exportWithProvenance(
        path = path,
        isOra = true,
        withPaper = withPaper,
        paperTextureCode = paperTextureCode,
        embedXmp = false,
        sealedUtcEpochS = sealedUtcEpochS,
        engineVersion = engineVersion,
        platform = platform,
        signer = signer,
    )

    private fun exportWithProvenance(
        path: String,
        isOra: Boolean,
        withPaper: Boolean,
        paperTextureCode: Int,
        embedXmp: Boolean,
        sealedUtcEpochS: Long,
        engineVersion: String?,
        platform: String?,
        signer: (ByteArray) -> ByteArray?,
    ): Int = withEngine { e ->
        val stableRef = StableRef.create(IosSignCallbackHolder(signer))
        try {
            memScoped {
                val p = alloc<es_provenance_export_params>().apply {
                    struct_size = sizeOf<es_provenance_export_params>().toUInt()
                    engine_version = engineVersion?.cstr?.ptr
                    this.platform = platform?.cstr?.ptr
                    with_paper = if (withPaper) 1 else 0
                    paper_texture_code = paperTextureCode
                    embed_xmp = if (embedXmp) 1 else 0
                    sealed_utc_epoch_s = sealedUtcEpochS
                    sign_fn = iosProvenanceSignTrampoline
                    sign_user_data = stableRef.asCPointer()
                }
                if (isOra) {
                    es_export_ora_with_provenance(e, path, p.ptr)
                } else {
                    es_export_png_with_provenance(e, path, p.ptr)
                }
            }
        } finally {
            stableRef.dispose()
        }
    }

    private fun copyLutTo(src: ByteArray, dst: CArrayPointer<UByteVar>) {
        for (i in 0 until 256) {
            dst[i] = if (i < src.size) src[i].toUByte() else i.toUByte()
        }
    }

    private fun readLutFrom(src: CArrayPointer<UByteVar>): ByteArray =
        ByteArray(256) { src[it].toByte() }

    private fun writeUtf8To(text: String, dst: CArrayPointer<ByteVar>, capacity: Int) {
        if (capacity <= 0) return
        val bytes = text.encodeToByteArray()
        var len = min(bytes.size, capacity - 1)
        while (len > 0 && len < bytes.size && (bytes[len].toInt() and 0xC0) == 0x80) {
            len--
        }
        for (i in 0 until len) {
            dst[i] = bytes[i]
        }
        dst[len] = 0.toByte()
    }
}

/** Fonctions du moteur indépendantes d'un document ouvert. */
object IosEngineFiles {
    fun importDocument(
        srcPath: String,
        destDir: String,
        canvasMaxSide: Int,
    ): Int = importDocument(srcPath, destDir, canvasMaxSide, StringBuilder())

    fun importDocument(
        srcPath: String,
        destDir: String,
        canvasMaxSide: Int,
        warnings: StringBuilder,
    ): Int = memScoped {
        val cap = 2048
        val buf = allocArray<ByteVar>(cap)
        val rc = es_import_document(srcPath, destDir, canvasMaxSide, buf, cap)
        val msg = buf.toKString()
        if (msg.isNotEmpty()) {
            warnings.append(msg)
        }
        rc
    }

    fun benchLz4(tiles: Int): Int = es_bench_lz4(tiles)

    fun provenanceBuildTsq(digest32: ByteArray, nonce8: ByteArray): ByteArray? {
        if (digest32.size != 32 || nonce8.size != 8) return null
        return memScoped {
            val lenVar = alloc<ULongVar>()
            val cap = 128
            val buf = allocArray<UByteVar>(cap)
            val rc = digest32.usePinned { dPin ->
                nonce8.usePinned { nPin ->
                    es_provenance_build_tsq(
                        dPin.addressOf(0).reinterpret(),
                        nPin.addressOf(0).reinterpret(),
                        buf,
                        cap.toULong(),
                        lenVar.ptr,
                    )
                }
            }
            if (rc != EsquisseConstants.ES_OK) return@memScoped null
            ByteArray(lenVar.value.toInt()) { buf[it].toByte() }
        }
    }

    fun provenanceInspectReceipt(
        receiptBytes: ByteArray,
        expectedDigest32: ByteArray,
    ): IosProvenanceReceiptInfo? {
        if (expectedDigest32.size != 32 || receiptBytes.isEmpty()) return null
        return memScoped {
            val info = alloc<es_provenance_receipt_info>().apply {
                struct_size = sizeOf<es_provenance_receipt_info>().toUInt()
            }
            val rc = receiptBytes.usePinned { rPin ->
                expectedDigest32.usePinned { dPin ->
                    es_provenance_inspect_receipt(
                        rPin.addressOf(0).reinterpret(),
                        receiptBytes.size.toULong(),
                        dPin.addressOf(0).reinterpret(),
                        info.ptr,
                    )
                }
            }
            IosProvenanceReceiptInfo(
                ok = rc == EsquisseConstants.ES_OK,
                kind = info.kind,
                status = info.status,
                hasGenTime = info.has_gen_time != 0,
                genTimeEpochS = info.gen_time_epoch_s,
                genTimeUtc = info.gen_time_utc.toKString(),
            )
        }
    }

    fun provenanceInspectPng(path: String): String? = readProvenanceInspectJson(path, isOra = false)

    fun provenanceInspectOra(path: String): String? = readProvenanceInspectJson(path, isOra = true)

    private fun readProvenanceInspectJson(path: String, isOra: Boolean): String? = memScoped {
        val lenVar = alloc<ULongVar>()
        val rcSize = if (isOra) {
            es_provenance_inspect_ora(path, null, 0uL, lenVar.ptr)
        } else {
            es_provenance_inspect_png(path, null, 0uL, lenVar.ptr)
        }
        if (rcSize != EsquisseConstants.ES_OK || lenVar.value == 0uL) return@memScoped null
        val size = lenVar.value.toInt()
        val buf = allocArray<UByteVar>(size)
        val rc = if (isOra) {
            es_provenance_inspect_ora(path, buf, size.toULong(), lenVar.ptr)
        } else {
            es_provenance_inspect_png(path, buf, size.toULong(), lenVar.ptr)
        }
        if (rc != EsquisseConstants.ES_OK) return@memScoped null
        ByteArray(lenVar.value.toInt()) { buf[it].toByte() }.decodeToString()
    }

    fun provenanceReplayVerify(params: IosProvenanceReplayParams): IosProvenanceReplayResult? = memScoped {
        val p = alloc<es_provenance_replay_params>().apply {
            struct_size = sizeOf<es_provenance_replay_params>().toUInt()
            journal_path = params.journalPath.cstr.ptr
            assets_dir = params.assetsDir?.cstr?.ptr
            temp_work_dir = params.tempWorkDir?.cstr?.ptr
            canvas_w = params.canvasWidth.toUInt()
            canvas_h = params.canvasHeight.toUInt()
            with_paper = if (params.withPaper) 1 else 0
            paper_tint_argb = params.paperTintArgb.toUInt()
            paper_grain = params.paperGrain
            if (params.expectedChainHeadSha256 != null && params.expectedChainHeadSha256.size == 32) {
                has_expected_chain_head = 1
                for (i in 0 until 32) {
                    expected_chain_head_sha256[i] = params.expectedChainHeadSha256[i].toUByte()
                }
            }
            if (params.expectedPixelsSha256 != null && params.expectedPixelsSha256.size == 32) {
                has_expected_pixels_sha256 = 1
                for (i in 0 until 32) {
                    expected_pixels_sha256[i] = params.expectedPixelsSha256[i].toUByte()
                }
            }
            if (params.expectedPhash64 != null && params.expectedDhash64 != null) {
                has_expected_phash = 1
                expected_phash_64 = params.expectedPhash64
                expected_dhash_64 = params.expectedDhash64
            }
            max_phash_dist = params.maxPhashDist
            max_dhash_dist = params.maxDhashDist
            if (params.expectedStrokeCount != null &&
                params.expectedTotalSampleCount != null &&
                params.expectedLastSeq != null
            ) {
                has_expected_counts = 1
                expected_stroke_count = params.expectedStrokeCount
                expected_total_sample_count = params.expectedTotalSampleCount
                expected_last_seq = params.expectedLastSeq
            }
            reference_png_path = params.referencePngPath?.cstr?.ptr
        }
        val res = alloc<es_provenance_replay_result>().apply {
            struct_size = sizeOf<es_provenance_replay_result>().toUInt()
        }
        val rc = es_provenance_replay_verify(p.ptr, res.ptr)
        if (rc != EsquisseConstants.ES_OK) return@memScoped null
        IosProvenanceReplayResult(
            verdict = res.verdict,
            canvasWidth = res.canvas_w.toInt(),
            canvasHeight = res.canvas_h.toInt(),
            replayedLastSeq = res.replayed_last_seq,
            replayedRecordCount = res.replayed_record_count,
            replayedStrokeCount = res.replayed_stroke_count,
            replayedTotalSampleCount = res.replayed_total_sample_count,
            replayedChainHeadSha256 = ByteArray(32) { res.replayed_chain_head_sha256[it].toByte() },
            replayedPixelsSha256 = ByteArray(32) { res.replayed_pixels_sha256[it].toByte() },
            replayedPhash64 = res.replayed_phash_64,
            replayedDhash64 = res.replayed_dhash_64,
            phashDistance = res.phash_distance,
            dhashDistance = res.dhash_distance,
            maxChannelDiff = res.max_channel_diff,
        )
    }
}

/** Résumé des compteurs de provenance (`es_provenance_summary`). */
data class IosProvenanceSummary(
    val state: Int,
    val genesisMode: Int,
    val documentId: String,
    val initialStateSha256: ByteArray,
    val chainHeadSha256: ByteArray,
    val lastSeq: ULong,
    val recordCount: ULong,
    val createdUtcEpochS: Long,
    val sessionCount: ULong,
    val activeDrawDurationMs: ULong,
    val strokeCount: ULong,
    val cancelledStrokeCount: ULong,
    val totalSampleCount: ULong,
    val undoCount: ULong,
    val redoCount: ULong,
    val fillCount: ULong,
    val transformCount: ULong,
    val adjustCount: ULong,
    val strokesByInput: List<ULong>,
    val samplesWithHardwarePressure: ULong,
    val samplesWithTilt: ULong,
    val osVerifiedEventCount: ULong,
    val accessibilityGeneratedCount: ULong,
    val obscuredWindowCount: ULong,
    val pressureMeanMilli: ULong,
    val pressureStddevMilli: ULong,
    val speedMeanPxS: ULong,
    val speedStddevPxS: ULong,
    val pauseP50Ms: ULong,
    val pauseP90Ms: ULong,
    val cancelledRateBps: ULong,
    val importRecordCount: ULong,
    val selectiveUndoCount: ULong,
    val forkLayerCount: ULong,
    val textRecordCount: ULong,
)

/** Paramètres de préparation du manifeste (`es_provenance_manifest_params`). */
data class IosProvenanceManifestParams(
    val engineVersion: String? = null,
    val platform: String? = null,
    val withPaper: Boolean = true,
    val paperTextureCode: Int = 0,
    val canonicalPixelsSha256: ByteArray = ByteArray(32),
    val phash64: ULong = 0uL,
    val dhash64: ULong = 0uL,
    val artifactFormat: String = "png",
    val artifactSha256: ByteArray = ByteArray(32),
    val oraEntriesSha256: ByteArray? = null,
    val sealedUtcEpochS: Long = 0L,
)

/** Résultat d'inspection d'un reçu `.tsr` ou `.ots` (`es_provenance_receipt_info`). */
data class IosProvenanceReceiptInfo(
    val ok: Boolean,
    val kind: Int,
    val status: Int,
    val hasGenTime: Boolean,
    val genTimeEpochS: Long,
    val genTimeUtc: String,
)

/** Paramètres du rejeu déterministe Niveau 2 (`es_provenance_replay_params`). */
data class IosProvenanceReplayParams(
    val journalPath: String,
    val assetsDir: String? = null,
    val tempWorkDir: String? = null,
    val canvasWidth: Int = 0,
    val canvasHeight: Int = 0,
    val withPaper: Boolean = true,
    val paperTintArgb: Int = 0xFFF7F4EE.toInt(),
    val paperGrain: Float = 0.03f,
    val expectedChainHeadSha256: ByteArray? = null,
    val expectedPixelsSha256: ByteArray? = null,
    val expectedPhash64: ULong? = null,
    val expectedDhash64: ULong? = null,
    val maxPhashDist: Int = 0,
    val maxDhashDist: Int = 0,
    val expectedStrokeCount: ULong? = null,
    val expectedTotalSampleCount: ULong? = null,
    val expectedLastSeq: ULong? = null,
    val referencePngPath: String? = null,
)

/** Résultat du rejeu déterministe Niveau 2 (`es_provenance_replay_result`). */
data class IosProvenanceReplayResult(
    val verdict: Int,
    val canvasWidth: Int,
    val canvasHeight: Int,
    val replayedLastSeq: ULong,
    val replayedRecordCount: ULong,
    val replayedStrokeCount: ULong,
    val replayedTotalSampleCount: ULong,
    val replayedChainHeadSha256: ByteArray,
    val replayedPixelsSha256: ByteArray,
    val replayedPhash64: ULong,
    val replayedDhash64: ULong,
    val phashDistance: Int,
    val dhashDistance: Int,
    val maxChannelDiff: Int,
)

private class IosSignCallbackHolder(val signer: (ByteArray) -> ByteArray?)

private val iosProvenanceSignTrampoline = staticCFunction {
    manifestPtr: CPointer<UByteVar>?,
    manifestLen: size_t,
    outPtr: CPointer<UByteVar>?,
    outCapacity: size_t,
    outLenPtr: CPointer<ULongVar>?,
    userData: COpaquePointer?,
    ->
    if (manifestPtr == null || outLenPtr == null || userData == null) {
        EsquisseConstants.ES_ERR_ARGUMENT
    } else {
        try {
            val holder = userData.asStableRef<IosSignCallbackHolder>().get()
            val manifestBytes = ByteArray(manifestLen.toInt()) { manifestPtr[it].toByte() }
            val envelope = holder.signer(manifestBytes)
            if (envelope == null || envelope.isEmpty()) {
                EsquisseConstants.ES_ERR_STATE
            } else {
                outLenPtr.pointed.value = envelope.size.toULong()
                if (outPtr == null || outCapacity < envelope.size.toULong()) {
                    EsquisseConstants.ES_ERR_ARGUMENT
                } else {
                    for (i in envelope.indices) {
                        outPtr[i] = envelope[i].toUByte()
                    }
                    EsquisseConstants.ES_OK
                }
            }
        } catch (_: Throwable) {
            EsquisseConstants.ES_ERR_STATE
        }
    }
}
