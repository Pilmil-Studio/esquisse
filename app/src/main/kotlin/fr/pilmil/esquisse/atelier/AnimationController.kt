package fr.pilmil.esquisse.atelier

import android.content.Context
import android.graphics.Bitmap
import android.util.LruCache
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.EngineNode
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.timelapse.TimelapseEncoder
import fr.pilmil.esquisse.timelapse.TimelapseFrameSource
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.withContext
import java.io.File
import java.nio.ByteBuffer
import kotlin.coroutines.resume

/**
 * Contrôleur de la timeline d'animation image par image (évolution 08-C).
 *
 * Chaque image correspond à un calque ou groupe de premier niveau du document.
 * La pelure d'oignon est composée par le moteur sans dupliquer les tuiles.
 */
class AnimationController(
    private val context: Context,
    private val atelier: AtelierController,
    private val view: EsquisseCanvasView,
    initialFps: Int,
    initialBgLayerId: Int,
    initialHolds: Map<Int, Int>,
    private val onPersist: (mode: Boolean, fps: Int, bgLayerId: Int, holds: Map<Int, Int>) -> Unit,
) {
    var active by mutableStateOf(false)
        private set
    private var currentFrameId by mutableIntStateOf(-1)
    val currentIndex: Int
        get() = frames().indexOfFirst { it.id == currentFrameId }.coerceAtLeast(0)
    var fps by mutableIntStateOf(initialFps.coerceIn(MIN_FPS, MAX_FPS))
    var onionPrev by mutableStateOf(true)
    var onionNext by mutableStateOf(true)
    var isPlaying by mutableStateOf(false)
    var bgLayerId by mutableIntStateOf(initialBgLayerId)
        private set
    private var frameHolds by mutableStateOf(initialHolds)

    private data class FramePreviewKey(val layerId: Int, val backgroundId: Int, val maxSide: Int)

    private val cacheRevision = java.util.concurrent.atomic.AtomicInteger()
    private val frameCache = object : LruCache<FramePreviewKey, Bitmap>(view.animationPreviewCacheBytes) {
        override fun sizeOf(key: FramePreviewKey, value: Bitmap): Int = value.allocationByteCount
    }

    /** Images ordonnées du bas vers le haut (hors fond partagé). */
    fun frames(): List<EngineNode> = AnimationTiming.frames(atelier.nodes, bgLayerId)

    fun open(chooseDefaultBackground: Boolean = true) {
        val all = AnimationTiming.frames(atelier.nodes, -1)
        if (all.isEmpty()) return
        if (all.size >= 2 && bgLayerId < 0 && chooseDefaultBackground) {
            bgLayerId = all.first().id
        }
        val activeRoot = LayerListModel.ancestors(atelier.nodes, atelier.activeLayerId).lastOrNull()?.id
            ?: atelier.activeLayerId
        val frames = frames()
        currentFrameId = frames.firstOrNull { it.id == activeRoot }?.id ?: frames.firstOrNull()?.id ?: -1
        active = true
        persistTiming()
        syncEngine()
    }

    fun close() {
        if (!active) return
        isPlaying = false
        active = false
        persistTiming()
        invalidateCache()
        view.runOnEngine(redraw = true) { e ->
            e.setAnimationOptions(
                enabled = false,
                activeFrameLayer = -1,
                prevFrameLayer = -1,
                nextFrameLayer = -1,
                bgLayerId = -1,
            )
        }
    }

    fun holdForFrame(id: Int): Int = frameHolds[id] ?: 1

    fun setCurrentHold(ticks: Int) {
        val id = frames().getOrNull(currentIndex)?.id ?: return
        val oldHold = holdForFrame(id)
        val newHold = ticks.coerceIn(1, AnimationTiming.MAX_HOLD)
        if (newHold == oldHold) return
        frameHolds = if (newHold == 1) frameHolds - id else frameHolds + (id to newHold)
    }

    fun persistTiming() {
        onPersist(active, fps, bgLayerId, frameHolds)
    }

    fun onLayerStackChanged() {
        val nodes = atelier.nodes
        if (nodes.isEmpty()) return
        val ids = nodes.mapTo(mutableSetOf()) { it.id }
        val liveHolds = frameHolds.filterKeys { it in ids }
        if (liveHolds != frameHolds || (bgLayerId > 0 && bgLayerId !in ids)) {
            frameHolds = liveHolds
            if (bgLayerId !in ids) bgLayerId = -1
            persistTiming()
        }
        invalidateCache()
        syncEngine()
    }

    fun selectFrame(index: Int) {
        val frames = frames()
        if (frames.isEmpty()) return
        currentFrameId = frames[index.coerceIn(0, frames.lastIndex)].id
        syncEngine()
    }

    fun setBgShared(shared: Boolean) {
        val all = AnimationTiming.frames(atelier.nodes, -1)
        bgLayerId = if (shared && all.size >= 2) all.first().id else -1
        persistTiming()
        invalidateCache()
        syncEngine()
    }

    fun toggleOnionPrev() {
        onionPrev = !onionPrev
        syncEngine()
    }

    fun toggleOnionNext() {
        onionNext = !onionNext
        syncEngine()
    }

    var currentFrameLinked by mutableStateOf(false)
        private set

    fun detachCurrentFrame() {
        val id = currentFrameId
        view.runOnEngine(redraw = true) { engine ->
            val rc = engine.detachLinkedRaster(id)
            if (rc == EsquisseConstants.ES_OK) {
                invalidateCache()
                atelier.refreshLayers()
            }
            view.post {
                if (rc == EsquisseConstants.ES_OK) syncEngine() else atelier.reportError(rc)
            }
        }
    }

    fun addFrame(linked: Boolean = false) {
        val frames = frames()
        val curId = frames.getOrNull(currentIndex)?.id ?: -1
        val insertAt = LayerListModel.insertionAbove(atelier.nodes, curId).rootIndex
        view.runOnEngine(redraw = true) { e ->
            val newId = if (linked) e.addLinkedRaster(curId, insertAt) else e.layerAdd(insertAt)
            if (newId > 0) {
                atelier.refreshLayers()
                invalidateCache()
                view.post {
                    currentFrameId = newId
                    if (newId in frameHolds) {
                        frameHolds = frameHolds - newId
                        persistTiming()
                    }
                    if (frames().any { it.id == newId }) syncEngine()
                }
            } else {
                view.post { atelier.reportError(newId) }
            }
        }
    }

    fun deleteCurrentFrame() {
        val frames = frames()
        if (frames.size <= 1) return
        val index = currentIndex
        val target = frames[index]
        if (atelier.refuseStructure(target.id)) return
        val nextId = (frames.getOrNull(index + 1) ?: frames[index - 1]).id
        view.runOnEngine(redraw = true) { e ->
            val rc = if (target.isGroup) e.groupRemove(target.id) else e.layerRemove(target.id)
            if (rc == EsquisseConstants.ES_OK) {
                atelier.refreshLayers()
                invalidateCache()
                view.post {
                    currentFrameId = nextId
                    syncEngine()
                }
            }
        }
    }

    fun invalidateCache() {
        cacheRevision.incrementAndGet()
        frameCache.evictAll()
    }

    fun syncEngine() {
        if (!active) return
        val frames = frames()
        if (frames.isEmpty()) return
        val idx = currentIndex.coerceIn(0, frames.lastIndex)
        val curId = frames[idx].id
        currentFrameId = curId
        val activeId = AnimationTiming.drawingLayer(atelier.nodes, curId, atelier.activeLayerId) ?: return
        val prevId = if (onionPrev && idx > 0) frames[idx - 1].id else -1
        val nextId = if (onionNext && idx + 1 < frames.size) frames[idx + 1].id else -1
        if (activeId != atelier.activeLayerId) atelier.selectLayer(activeId)
        view.runOnEngine(redraw = true) { e ->
            val linked = e.linkedRasterSource(curId) > 0
            view.post { if (currentFrameId == curId) currentFrameLinked = linked }
            e.setAnimationOptions(
                enabled = true,
                activeFrameLayer = curId,
                prevFrameLayer = prevId,
                nextFrameLayer = nextId,
                prevAlpha = 0.30f,
                nextAlpha = 0.15f,
                bgLayerId = bgLayerId,
            )
            atelier.refreshLayers(withThumbs = false)
        }
    }

    suspend fun getCachedFramePreview(layerId: Int, maxSide: Int = 512): Bitmap? {
        val background = bgLayerId
        val key = FramePreviewKey(layerId, background, maxSide)
        val revision = cacheRevision.get()
        frameCache.get(key)?.let { return it }
        val bmp = suspendCancellableCoroutine<Bitmap?> { cont ->
            view.runOnEngine { e ->
                if (!cont.isActive) return@runOnEngine
                val raw = ByteArray(maxSide * maxSide * 4)
                val dims = e.renderAnimationFrame(layerId, background, maxSide, raw)
                val out = if (dims != null) {
                    runCatching {
                        Bitmap.createBitmap(dims.first, dims.second, Bitmap.Config.ARGB_8888).also {
                            it.copyPixelsFromBuffer(ByteBuffer.wrap(raw, 0, dims.first * dims.second * 4))
                            it.setHasAlpha(false)
                        }
                    }.getOrNull()
                } else {
                    null
                }
                cont.resume(out)
            }
        }
        if (cacheRevision.get() != revision) return null
        if (bmp != null) frameCache.put(key, bmp)
        return bmp
    }

    fun exportGif(scope: CoroutineScope, onDone: (File?, Int) -> Unit) {
        val frames = frames()
        if (frames.isEmpty()) {
            onDone(null, EsquisseConstants.ES_ERR_STATE)
            return
        }
        val ids = frames.map { it.id }.toIntArray()
        val holds = IntArray(ids.size) { holdForFrame(ids[it]) }
        val background = bgLayerId
        val animFps = fps
        val dir = File(context.cacheDir, "exports").apply { mkdirs() }
        val out = File(dir, "esquisse_anim_${System.currentTimeMillis()}.gif")
        scope.launch(Dispatchers.IO) {
            val rc = suspendCancellableCoroutine<Int> { cont ->
                view.runOnEngine { e ->
                    if (!cont.isActive) return@runOnEngine
                    cont.resume(e.exportAnimationGif(out.absolutePath, EXPORT_MAX_SIDE, ids, holds, background, animFps))
                }
            }
            if (rc != EsquisseConstants.ES_OK) out.delete()
            withContext(Dispatchers.Main) {
                onDone(if (rc == EsquisseConstants.ES_OK) out else null, rc)
            }
        }
    }

    fun exportMp4(scope: CoroutineScope, onDone: (File?, Int) -> Unit) {
        val frames = frames()
        if (frames.isEmpty()) {
            onDone(null, EsquisseConstants.ES_ERR_STATE)
            return
        }
        val schedule = AnimationTiming.Schedule(frames.map { holdForFrame(it.id) })
        val background = bgLayerId
        val animFps = fps.coerceIn(MIN_FPS, MAX_FPS)
        scope.launch(Dispatchers.IO) {
            var file: File? = null
            var rc = EsquisseConstants.ES_OK
            try {
                val src = object : TimelapseFrameSource {
                    override var width: Int = 0
                    override var height: Int = 0
                    private val frame = ByteArray(EXPORT_MAX_SIDE * EXPORT_MAX_SIDE * 4)
                    private var renderedIndex = -1

                    fun prepare(): Boolean {
                        val dims = renderFrameBlocking(frames[0].id, frame) ?: return false
                        width = dims.first
                        height = dims.second
                        renderedIndex = 0
                        return true
                    }

                    override fun next(out: ByteArray): Boolean {
                        val index = schedule.nextIndex() ?: return false
                        if (renderedIndex != index) {
                            val dims = renderFrameBlocking(frames[index].id, frame)
                            check(dims != null && dims.first == width && dims.second == height)
                            renderedIndex = index
                        }
                        frame.copyInto(out, endIndex = width * height * 4)
                        return true
                    }

                    private fun renderFrameBlocking(layerId: Int, out: ByteArray): Pair<Int, Int>? {
                        var res: Pair<Int, Int>? = null
                        val latch = java.util.concurrent.CountDownLatch(1)
                        view.runOnEngine { e ->
                            try {
                                res = e.renderAnimationFrame(layerId, background, EXPORT_MAX_SIDE, out)
                            } finally {
                                latch.countDown()
                            }
                        }
                        return if (latch.await(10, java.util.concurrent.TimeUnit.SECONDS)) res else null
                    }
                }
                if (!src.prepare()) {
                    rc = EsquisseConstants.ES_ERR_STATE
                } else {
                    file = TimelapseEncoder().encodeToCacheMp4(
                        context,
                        src,
                        "anim_${System.currentTimeMillis()}",
                        totalFramesHint = schedule.totalTicks,
                        fps = animFps,
                    )
                }
            } catch (_: Throwable) {
                rc = EsquisseConstants.ES_ERR_IO
            } finally {
                withContext(Dispatchers.Main) {
                    onDone(file, rc)
                }
            }
        }
    }

    companion object {
        const val MIN_FPS = 4
        const val MAX_FPS = 24
        private const val EXPORT_MAX_SIDE = 720
    }
}
