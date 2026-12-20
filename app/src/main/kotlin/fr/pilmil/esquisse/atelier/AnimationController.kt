package fr.pilmil.esquisse.atelier

import android.content.Context
import android.graphics.Bitmap
import android.util.LruCache
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.EngineLayer
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.timelapse.TimelapseEncoder
import fr.pilmil.esquisse.timelapse.TimelapseFrameSource
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.nio.ByteBuffer
import kotlin.coroutines.resume
import kotlin.coroutines.suspendCoroutine
import kotlin.math.max

/**
 * Contrôleur de la timeline d'animation image par image (évolution 08-C).
 *
 * Chaque image correspond à un calque de dessin du document ; le calque du bas
 * (si présent) sert de fond partagé. La pelure d'oignon est gérée au niveau de la
 * composition dans le moteur sans dupliquer les tuiles.
 */
class AnimationController(
    private val context: Context,
    private val atelier: AtelierController,
    private val view: EsquisseCanvasView,
    private val onPersist: (mode: Boolean, fps: Int, bgLayerId: Int) -> Unit = { _, _, _ -> },
    private val sheetDir: File? = null,
) {
    var active by mutableStateOf(false)
        private set
    var currentIndex by mutableIntStateOf(0)
        private set
    var fps by mutableIntStateOf(DEFAULT_FPS)
    var onionPrev by mutableStateOf(true)
    var onionNext by mutableStateOf(true)
    var isPlaying by mutableStateOf(false)
    var bgLayerId by mutableIntStateOf(-1)
        private set
    var holdFrames by mutableStateOf<Map<Int, Int>>(emptyMap())
        private set

    // Cache LRU borné à 12 Mo d'images composées à la taille d'aperçu pour une lecture fluide à 12 ips.
    private val frameCache = object : LruCache<Int, Bitmap>(MAX_CACHE_BYTES) {
        override fun sizeOf(key: Int, value: Bitmap): Int = value.byteCount
    }

    /** Calques-images ordonnés du bas vers le haut (hors fond partagé). */
    fun frameLayers(): List<EngineLayer> =
        atelier.layers.filter { it.id != bgLayerId }

    fun open(initialFps: Int? = null, initialBgLayerId: Int? = null) {
        if (initialFps != null) fps = initialFps.coerceIn(MIN_FPS, MAX_FPS)
        if (sheetDir != null) {
            holdFrames = LibraryRepository(context.filesDir).readFeuilletAnimationHolds(sheetDir)
        }
        val all = atelier.layers
        if (initialBgLayerId != null && (initialBgLayerId < 0 || all.any { it.id == initialBgLayerId })) {
            bgLayerId = initialBgLayerId
        } else if (all.size >= 2 && bgLayerId < 0) {
            bgLayerId = all.first().id
        }
        val frames = frameLayers()
        val idx = frames.indexOfFirst { it.id == atelier.activeLayerId }.coerceAtLeast(0)
        currentIndex = idx
        active = true
        onPersist(true, fps, bgLayerId)
        syncEngine()
    }

    fun close() {
        isPlaying = false
        active = false
        onPersist(false, fps, bgLayerId)
        frameCache.evictAll()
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

    fun selectFrame(index: Int) {
        val frames = frameLayers()
        if (frames.isEmpty()) return
        currentIndex = index.coerceIn(0, frames.lastIndex)
        syncEngine()
    }

    fun setBgShared(shared: Boolean) {
        bgLayerId = if (shared && atelier.layers.size >= 2) atelier.layers.first().id else -1
        invalidateCache()
        val frames = frameLayers()
        if (currentIndex >= frames.size) currentIndex = max(0, frames.lastIndex)
        syncEngine()
    }

    fun holdFor(layerId: Int): Int = AnimationHoldMath.holdFor(layerId, holdFrames)

    fun setFrameHold(layerId: Int, count: Int) {
        val updated = AnimationHoldMath.withHold(holdFrames, layerId, count)
        if (updated == holdFrames) return
        holdFrames = updated
        if (sheetDir != null) {
            LibraryRepository(context.filesDir).saveFeuilletAnimationHolds(sheetDir, updated)
        }
    }

    fun totalTicks(): Int = AnimationHoldMath.totalTicks(frameLayers().map { it.id }, holdFrames)

    fun tickToLayerIndex(tick: Int): Int = AnimationHoldMath.tickToLayerIndex(tick, frameLayers().map { it.id }, holdFrames)

    /** Durée d'affichage (ms) d'une image compte tenu du nombre d'ips et de son maintien. */
    fun frameDelayMs(layerId: Int): Long = AnimationHoldMath.frameDelayMs(fps, holdFor(layerId))

    fun toggleOnionPrev() {
        onionPrev = !onionPrev
        syncEngine()
    }

    fun toggleOnionNext() {
        onionNext = !onionNext
        syncEngine()
    }

    fun addFrame() {
        val frames = frameLayers()
        val insertAt = if (frames.isEmpty()) 0 else {
            val curId = frames[currentIndex.coerceIn(0, frames.lastIndex)].id
            val rawIdx = atelier.layers.indexOfFirst { it.id == curId }
            if (rawIdx >= 0) rawIdx + 1 else atelier.layers.size
        }
        view.runOnEngine(redraw = true) { e ->
            val newId = e.layerAdd(insertAt)
            if (newId > 0) {
                atelier.refreshLayers()
                invalidateCache()
                val updatedHolds = AnimationHoldMath.withHold(holdFrames, target.id, AnimationHoldMath.DEFAULT_HOLD)
                if (updatedHolds != holdFrames) {
                    holdFrames = updatedHolds
                    if (sheetDir != null) {
                        LibraryRepository(context.filesDir).saveFeuilletAnimationHolds(sheetDir, updatedHolds)
                    }
                }
                view.post {
                    currentIndex = frameLayers().indexOfFirst { it.id == newId }.coerceAtLeast(0)
                    syncEngine()
                }
            }
        }
    }

    fun deleteCurrentFrame() {
        val frames = frameLayers()
        if (frames.size <= 1) return
        val target = frames[currentIndex.coerceIn(0, frames.lastIndex)]
        view.runOnEngine(redraw = true) { e ->
            if (e.layerRemove(target.id) == EsquisseConstants.ES_OK) {
                atelier.refreshLayers()
                invalidateCache()
                val updatedHolds = AnimationHoldMath.withHold(holdFrames, target.id, AnimationHoldMath.DEFAULT_HOLD)
                if (updatedHolds != holdFrames) {
                    holdFrames = updatedHolds
                    if (sheetDir != null) {
                        LibraryRepository(context.filesDir).saveFeuilletAnimationHolds(sheetDir, updatedHolds)
                    }
                }
                view.post {
                    currentIndex = currentIndex.coerceIn(0, max(0, frameLayers().lastIndex))
                    syncEngine()
                }
            }
        }
    }

    fun invalidateCache() {
        frameCache.evictAll()
    }

    fun syncEngine() {
        if (!active) return
        val frames = frameLayers()
        if (frames.isEmpty()) return
        val idx = currentIndex.coerceIn(0, frames.lastIndex)
        val curId = frames[idx].id
        val prevId = if (onionPrev && idx > 0) frames[idx - 1].id else -1
        val nextId = if (onionNext && idx + 1 < frames.size) frames[idx + 1].id else -1
        view.runOnEngine(redraw = true) { e ->
            e.layerSetActive(curId)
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
        frameCache.get(layerId)?.let { return it }
        val bmp = suspendCoroutine<Bitmap?> { cont ->
            view.runOnEngine { e ->
                e.setAnimationOptions(
                    enabled = true,
                    activeFrameLayer = layerId,
                    prevFrameLayer = -1,
                    nextFrameLayer = -1,
                    prevAlpha = 0f,
                    nextAlpha = 0f,
                    bgLayerId = bgLayerId,
                )
                val raw = ByteArray(maxSide * maxSide * 4)
                val dims = e.renderThumbnail(maxSide, raw)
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
        if (bmp != null) {
            frameCache.put(layerId, bmp)
        }
        return bmp
    }

    fun exportGif(scope: CoroutineScope, onDone: (File?, Int) -> Unit) {
        val frames = frameLayers()
        if (frames.isEmpty()) {
            onDone(null, EsquisseConstants.ES_ERR_STATE)
            return
        }
        val ids = AnimationHoldMath.expandFrameIds(frames.map { it.id }, holdFrames).toIntArray()
        val dir = File(context.cacheDir, "exports").apply { mkdirs() }
        val out = File(dir, "esquisse_anim_${System.currentTimeMillis()}.gif")
        scope.launch(Dispatchers.IO) {
            val rc = suspendCoroutine<Int> { cont ->
                view.runOnEngine { e ->
                    cont.resume(e.exportAnimationGif(out.absolutePath, EXPORT_MAX_SIDE, ids, bgLayerId, fps))
                }
            }
            withContext(Dispatchers.Main) {
                onDone(if (rc == EsquisseConstants.ES_OK) out else null, rc)
            }
        }
    }

    fun exportMp4(scope: CoroutineScope, onDone: (File?, Int) -> Unit) {
        val frames = frameLayers()
        if (frames.isEmpty()) {
            onDone(null, EsquisseConstants.ES_ERR_STATE)
            return
        }
        val ids = AnimationHoldMath.expandFrameIds(frames.map { it.id }, holdFrames)
        val animFps = fps.coerceIn(MIN_FPS, MAX_FPS)
        scope.launch(Dispatchers.IO) {
            var file: File? = null
            var rc = EsquisseConstants.ES_OK
            try {
                val src = object : TimelapseFrameSource {
                    override var width: Int = 0
                    override var height: Int = 0
                    private var idx = 0
                    private var lastLayerId = -1
                    private var cachedBuf: ByteArray? = null

                    fun prepare(): Boolean {
                        val raw = ByteArray(EXPORT_MAX_SIDE * EXPORT_MAX_SIDE * 4)
                        val dims = renderFrameBlocking(ids[0], raw) ?: return false
                        width = dims.first
                        height = dims.second
                        lastLayerId = ids[0]
                        cachedBuf = raw.copyOf(width * height * 4)
                        idx = 0
                        return true
                    }

                    override fun next(out: ByteArray): Boolean {
                        if (idx >= ids.size) return false
                        val targetId = ids[idx++]
                        val prevBuf = cachedBuf
                        if (targetId == lastLayerId && prevBuf != null) {
                            System.arraycopy(prevBuf, 0, out, 0, minOf(prevBuf.size, out.size))
                            return true
                        }
                        val dims = renderFrameBlocking(targetId, out) ?: return false
                        if (dims.first != width || dims.second != height) return false
                        lastLayerId = targetId
                        val byteCount = width * height * 4
                        if (cachedBuf == null || cachedBuf!!.size != byteCount) {
                            cachedBuf = ByteArray(byteCount)
                        }
                        System.arraycopy(out, 0, cachedBuf!!, 0, minOf(byteCount, out.size))
                        return true
                    }

                    private fun renderFrameBlocking(layerId: Int, out: ByteArray): Pair<Int, Int>? {
                        var res: Pair<Int, Int>? = null
                        val latch = java.util.concurrent.CountDownLatch(1)
                        view.runOnEngine { e ->
                            e.setAnimationOptions(
                                enabled = true,
                                activeFrameLayer = layerId,
                                prevFrameLayer = -1,
                                nextFrameLayer = -1,
                                prevAlpha = 0f,
                                nextAlpha = 0f,
                                bgLayerId = bgLayerId,
                            )
                            res = e.renderThumbnail(EXPORT_MAX_SIDE, out)
                            latch.countDown()
                        }
                        latch.await()
                        return res
                    }
                }
                if (!src.prepare()) {
                    rc = EsquisseConstants.ES_ERR_STATE
                } else {
                    file = TimelapseEncoder().encodeToCacheMp4(
                        context,
                        src,
                        "anim_${System.currentTimeMillis()}",
                        totalFramesHint = ids.size,
                        fps = animFps,
                    )
                }
            } catch (_: Throwable) {
                rc = EsquisseConstants.ES_ERR_IO
            } finally {
                withContext(Dispatchers.Main) {
                    syncEngine()
                    onDone(file, rc)
                }
            }
        }
    }

    companion object {
        const val MIN_FPS = 4
        const val MAX_FPS = 24
        const val DEFAULT_FPS = 12
        const val MIN_HOLD = AnimationHoldMath.MIN_HOLD
        const val MAX_HOLD = AnimationHoldMath.MAX_HOLD
        const val DEFAULT_HOLD = AnimationHoldMath.DEFAULT_HOLD
        private const val EXPORT_MAX_SIDE = 720
        private const val MAX_CACHE_BYTES = 12 * 1024 * 1024
    }
}

/** Calculs purs de durée de maintien par image (testables sur JVM sans contexte Android). */
object AnimationHoldMath {
    const val MIN_HOLD = 1
    const val MAX_HOLD = 24
    const val DEFAULT_HOLD = 1

    fun holdFor(layerId: Int, holds: Map<Int, Int>): Int =
        holds[layerId]?.coerceIn(MIN_HOLD, MAX_HOLD) ?: DEFAULT_HOLD

    fun withHold(holds: Map<Int, Int>, layerId: Int, count: Int): Map<Int, Int> {
        val clamped = count.coerceIn(MIN_HOLD, MAX_HOLD)
        val next = holds.toMutableMap()
        if (clamped <= DEFAULT_HOLD) {
            next.remove(layerId)
        } else {
            next[layerId] = clamped
        }
        return next
    }

    fun totalTicks(frameIds: List<Int>, holds: Map<Int, Int>): Int =
        frameIds.sumOf { holdFor(it, holds) }

    fun tickToLayerIndex(tick: Int, frameIds: List<Int>, holds: Map<Int, Int>): Int {
        if (frameIds.isEmpty()) return 0
        val total = totalTicks(frameIds, holds)
        if (total <= 0) return 0
        val wrapped = ((tick % total) + total) % total
        var acc = 0
        for (i in frameIds.indices) {
            acc += holdFor(frameIds[i], holds)
            if (wrapped < acc) return i
        }
        return frameIds.lastIndex
    }

    fun expandFrameIds(frameIds: List<Int>, holds: Map<Int, Int>): List<Int> {
        if (frameIds.isEmpty()) return emptyList()
        val out = ArrayList<Int>(totalTicks(frameIds, holds))
        for (id in frameIds) {
            repeat(holdFor(id, holds)) { out.add(id) }
        }
        return out
    }

    fun frameDelayMs(fps: Int, holdCount: Int): Long {
        val baseMs = (1000L / fps.coerceIn(AnimationController.MIN_FPS, AnimationController.MAX_FPS)).coerceAtLeast(30L)
        return baseMs * holdCount.coerceIn(MIN_HOLD, MAX_HOLD)
    }
}
