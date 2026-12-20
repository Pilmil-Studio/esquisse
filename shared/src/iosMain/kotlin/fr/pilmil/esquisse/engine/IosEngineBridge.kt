@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class)

package fr.pilmil.esquisse.engine

import fr.pilmil.esquisse.native.es_brush_overrides
import fr.pilmil.esquisse.native.es_config
import fr.pilmil.esquisse.native.es_doc_checkpoint
import fr.pilmil.esquisse.native.es_doc_close
import fr.pilmil.esquisse.native.es_doc_open
import fr.pilmil.esquisse.native.es_engine
import fr.pilmil.esquisse.native.es_engine_create
import fr.pilmil.esquisse.native.es_engine_destroy
import fr.pilmil.esquisse.native.es_fill
import fr.pilmil.esquisse.native.es_history_state
import fr.pilmil.esquisse.native.es_layer_add
import fr.pilmil.esquisse.native.es_layer_count
import fr.pilmil.esquisse.native.es_layer_get
import fr.pilmil.esquisse.native.es_layer_info
import fr.pilmil.esquisse.native.es_layer_remove
import fr.pilmil.esquisse.native.es_layer_set_active
import fr.pilmil.esquisse.native.es_layer_set_props
import fr.pilmil.esquisse.native.es_metal_backend_create
import fr.pilmil.esquisse.native.es_metal_backend_destroy
import fr.pilmil.esquisse.native.es_metal_backend_release_memory
import fr.pilmil.esquisse.native.es_node_count
import fr.pilmil.esquisse.native.es_node_get
import fr.pilmil.esquisse.native.es_node_info
import fr.pilmil.esquisse.native.es_pick_color
import fr.pilmil.esquisse.native.es_raw_sample
import fr.pilmil.esquisse.native.es_redo
import fr.pilmil.esquisse.native.es_render_front_with_tip
import fr.pilmil.esquisse.native.es_render_full
import fr.pilmil.esquisse.native.es_set_input_options
import fr.pilmil.esquisse.native.es_set_present_options
import fr.pilmil.esquisse.native.es_set_shading
import fr.pilmil.esquisse.native.es_set_symmetry
import fr.pilmil.esquisse.native.es_stroke_add
import fr.pilmil.esquisse.native.es_stroke_begin
import fr.pilmil.esquisse.native.es_stroke_begin_custom
import fr.pilmil.esquisse.native.es_stroke_cancel
import fr.pilmil.esquisse.native.es_stroke_end
import fr.pilmil.esquisse.native.es_trim
import fr.pilmil.esquisse.native.es_undo
import kotlinx.cinterop.COpaquePointer
import kotlinx.cinterop.CPointer
import kotlinx.cinterop.UIntVar
import kotlinx.cinterop.addressOf
import kotlinx.cinterop.alloc
import kotlinx.cinterop.allocArray
import kotlinx.cinterop.get
import kotlinx.cinterop.memScoped
import kotlinx.cinterop.ptr
import kotlinx.cinterop.sizeOf
import kotlinx.cinterop.toKString
import kotlinx.cinterop.usePinned
import kotlinx.cinterop.value

/**
 * Implémentation iOS / iPadOS de [EngineBridge] via `cinterop` vers `EsquisseEngine.xcframework`
 * et la façade Metal (`es_metal_backend_*`). Toutes les méthodes doivent être appelées sur un unique thread.
 */
class IosEngineBridge(
    budgetBytes: Long,
    override val canvasWidth: Int,
    override val canvasHeight: Int,
    dpPerPx: Float,
    caMetalLayer: COpaquePointer? = null,
) : EngineBridge {
    private var backend: COpaquePointer? = es_metal_backend_create(caMetalLayer)
    private var engine: CPointer<es_engine>? = memScoped {
        val cfg = alloc<es_config>().apply {
            budget_bytes = budgetBytes.coerceIn(0L, UInt.MAX_VALUE.toLong()).toUInt()
            canvas_w = canvasWidth.toUInt()
            canvas_h = canvasHeight.toUInt()
            dp_per_px = dpPerPx
        }
        es_engine_create(cfg.ptr, backend)
    }

    override fun docOpen(dir: String): Int = withEngine { es_doc_open(it, dir) }

    override fun docCheckpoint(): Int = withEngine { es_doc_checkpoint(it) }

    override fun docClose(): Int = withEngine { es_doc_close(it) }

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
            val first = alloc<es_raw_sample>().apply {
                this.sx = sx
                this.sy = sy
                this.t_ms = tMs
                this.pressure = pressure
                this.touch_major = touchMajor
                this.tilt = tilt
                this.orientation = orientation
            }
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
            val first = alloc<es_raw_sample>().apply {
                this.sx = sx
                this.sy = sy
                this.t_ms = tMs
                this.pressure = pressure
                this.touch_major = touchMajor
                this.tilt = tilt
                this.orientation = orientation
            }
            val ov = alloc<es_brush_overrides>().apply {
                grain_strength = overrides.grainStrength
                hardness = overrides.hardness
                speed_sensitivity = overrides.speedSensitivity
                start_style = overrides.startStyle
                end_style = overrides.endStyle
                scatter = overrides.scatter
                tilt_response = overrides.tiltResponse
                fixed_aspect = overrides.fixedAspect
                tip_shape = overrides.tipShape
                wetness = overrides.wetPickup
            }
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

    override fun undo(): Int = withEngine { es_undo(it) }

    override fun redo(): Int = withEngine { es_redo(it) }

    override fun historyState(): Int = withEngine { es_history_state(it) }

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
            val tipBuf = allocArray<kotlinx.cinterop.FloatVar>(2)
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

    override fun layerCount(): Int = withEngine { es_layer_count(it) }

    override fun layerGet(index: Int): EngineLayer? {
        val e = engine ?: return null
        return memScoped {
            val info = alloc<es_layer_info>()
            if (es_layer_get(e, index, info.ptr) != EsquisseConstants.ES_OK) return@memScoped null
            EngineLayer(
                id = info.id,
                name = info.name.toKString(),
                opacity = info.opacity,
                blendMode = info.blend_mode,
                visible = info.visible != 0,
                alphaLock = info.alpha_lock != 0,
                clip = info.clip != 0,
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

    override fun setSymmetry(mode: Int, cx: Float, cy: Float, radialCount: Int): Int =
        withEngine { es_set_symmetry(it, mode, cx, cy, radialCount) }

    override fun setInputOptions(stringPullDp: Float, quickShape: Boolean): Int =
        withEngine { es_set_input_options(it, stringPullDp, if (quickShape) 1 else 0) }

    override fun setShading(on: Boolean, tiltRad: Float): Int =
        withEngine { es_set_shading(it, if (on) 1 else 0, tiltRad) }

    override fun setPresentOptions(
        paperArgb: Int,
        paperGrain: Float,
        grayscale: Boolean,
        grid: Int,
        gridSpacing: Float,
        gridColorArgb: Int,
    ): Int = withEngine {
        es_set_present_options(
            it,
            paperArgb.toUInt(),
            paperGrain,
            if (grayscale) 1 else 0,
            grid,
            gridSpacing,
            gridColorArgb.toUInt(),
        )
    }

    override fun pickColor(cx: Float, cy: Float): Long {
        val e = engine ?: return EsquisseConstants.ES_ERR_STATE.toLong()
        return memScoped {
            val out = alloc<UIntVar>()
            val rc = es_pick_color(e, cx, cy, out.ptr)
            if (rc == EsquisseConstants.ES_OK) out.value.toLong() else rc.toLong()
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

    override fun destroy() {
        engine?.let { es_engine_destroy(it) }
        engine = null
        backend?.let { es_metal_backend_destroy(it) }
        backend = null
    }

    private inline fun withEngine(block: (CPointer<es_engine>) -> Int): Int {
        val e = engine ?: return EsquisseConstants.ES_ERR_STATE
        return block(e)
    }
}
