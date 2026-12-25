@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class, kotlinx.cinterop.BetaInteropApi::class)

package fr.pilmil.esquisse.timelapse

import kotlinx.cinterop.ObjCObjectVar
import kotlinx.cinterop.UByteVar
import kotlinx.cinterop.addressOf
import kotlinx.cinterop.alloc
import kotlinx.cinterop.autoreleasepool
import kotlinx.cinterop.memScoped
import kotlinx.cinterop.plus
import kotlinx.cinterop.ptr
import kotlinx.cinterop.reinterpret
import kotlinx.cinterop.usePinned
import kotlinx.cinterop.value
import kotlinx.coroutines.delay
import platform.AVFoundation.AVAssetWriter
import platform.AVFoundation.AVAssetWriterInput
import platform.AVFoundation.AVAssetWriterInputPixelBufferAdaptor
import platform.AVFoundation.AVAssetWriterStatusCompleted
import platform.AVFoundation.AVAssetWriterStatusWriting
import platform.AVFoundation.AVFileTypeMPEG4
import platform.AVFoundation.AVMediaTypeVideo
import platform.AVFoundation.AVVideoCodecKey
import platform.AVFoundation.AVVideoCodecTypeH264
import platform.AVFoundation.AVVideoHeightKey
import platform.AVFoundation.AVVideoWidthKey
import platform.CoreMedia.CMTimeMake
import platform.CoreVideo.CVPixelBufferCreate
import platform.CoreVideo.CVPixelBufferGetBaseAddress
import platform.CoreVideo.CVPixelBufferGetBytesPerRow
import platform.CoreVideo.CVPixelBufferLockBaseAddress
import platform.CoreVideo.CVPixelBufferPoolCreatePixelBuffer
import platform.CoreVideo.CVPixelBufferRef
import platform.CoreVideo.CVPixelBufferRefVar
import platform.CoreVideo.CVPixelBufferRelease
import platform.CoreVideo.CVPixelBufferUnlockBaseAddress
import platform.CoreVideo.kCVPixelBufferHeightKey
import platform.CoreVideo.kCVPixelBufferPixelFormatTypeKey
import platform.CoreVideo.kCVPixelBufferWidthKey
import platform.CoreVideo.kCVPixelFormatType_32BGRA
import platform.CoreVideo.kCVReturnSuccess
import platform.Foundation.NSError
import platform.Foundation.NSFileManager
import platform.Foundation.NSURL
import platform.posix.memcpy
import platform.posix.usleep
import kotlin.math.min

/**
 * Encodeur vidéo MP4 (H.264) hors ligne pour l'export de timelapse sur iOS / iPadOS via `AVFoundation`.
 * Gère la contre-pression (`readyForMoreMediaData`), la réutilisation du pool de tampons,
 * la libération explicite de chaque `CVPixelBufferRef` et l'annulation propre.
 */
class IosTimelapseExporter(
    private val outputPath: String,
    private val width: Int,
    private val height: Int,
    private val fps: Int = 30,
) {
    private var writer: AVAssetWriter? = null
    private var input: AVAssetWriterInput? = null
    private var adaptor: AVAssetWriterInputPixelBufferAdaptor? = null
    private var frameIndex: Long = 0L
    private var cancelled: Boolean = false
    private var finished: Boolean = false

    val isReady: Boolean
        get() = !cancelled && !finished && writer?.status == AVAssetWriterStatusWriting

    init {
        if (width > 0 && height > 0 && fps > 0 && outputPath.isNotBlank()) {
            val url = NSURL.fileURLWithPath(outputPath)
            NSFileManager.defaultManager.removeItemAtURL(url, error = null)
            memScoped {
                val errVar = alloc<ObjCObjectVar<NSError?>>()
                val w = AVAssetWriter(uRL = url, fileType = AVFileTypeMPEG4, error = errVar.ptr)
                if (errVar.value == null) {
                    val settings: Map<Any?, Any?> = mapOf(
                        AVVideoCodecKey to AVVideoCodecTypeH264,
                        AVVideoWidthKey to width,
                        AVVideoHeightKey to height,
                    )
                    val inp = AVAssetWriterInput(mediaType = AVMediaTypeVideo, outputSettings = settings)
                    inp.expectsMediaDataInRealTime = false
                    val pixelAttrs: Map<Any?, Any?> = mapOf(
                        kCVPixelBufferPixelFormatTypeKey to kCVPixelFormatType_32BGRA.toInt(),
                        kCVPixelBufferWidthKey to width,
                        kCVPixelBufferHeightKey to height,
                    )
                    val adp = AVAssetWriterInputPixelBufferAdaptor(
                        assetWriterInput = inp,
                        sourcePixelBufferAttributes = pixelAttrs,
                    )
                    if (w.canAddInput(inp)) {
                        w.addInput(inp)
                        if (w.startWriting() && w.status == AVAssetWriterStatusWriting) {
                            w.startSessionAtSourceTime(CMTimeMake(0L, fps))
                            writer = w
                            input = inp
                            adaptor = adp
                        } else {
                            w.cancelWriting()
                        }
                    }
                }
            }
        }
    }

    /**
     * Ajoute une image RGBA8 (`width * height * 4` octets) convertie en BGRA dans le pixel buffer.
     * Attend par tranches courtes tant que l'encodeur n'est pas prêt (contre-pression bornée).
     */
    fun appendRgbaFrame(rgba: ByteArray): Boolean {
        val inp = input ?: return false
        val w = writer ?: return false
        if (cancelled || finished || rgba.size < width * height * 4) return false

        var waits = 0
        while (!inp.readyForMoreMediaData) {
            if (cancelled || finished || w.status != AVAssetWriterStatusWriting || waits >= MAX_BACKPRESSURE_POLLS) {
                return false
            }
            usleep(POLL_INTERVAL_US)
            waits += 1
        }
        return encodeFrame(rgba)
    }

    /** Variante suspendue pour l'appel depuis une coroutine sans bloquer le thread appelant. */
    suspend fun appendRgbaFrameSuspending(rgba: ByteArray): Boolean {
        val inp = input ?: return false
        val w = writer ?: return false
        if (cancelled || finished || rgba.size < width * height * 4) return false

        var waits = 0
        while (!inp.readyForMoreMediaData) {
            if (cancelled || finished || w.status != AVAssetWriterStatusWriting || waits >= MAX_BACKPRESSURE_POLLS) {
                return false
            }
            delay(POLL_INTERVAL_MS)
            waits += 1
        }
        return encodeFrame(rgba)
    }

    private fun encodeFrame(rgba: ByteArray): Boolean {
        val w = writer ?: return false
        val adp = adaptor ?: return false
        if (cancelled || finished || w.status != AVAssetWriterStatusWriting) return false

        return autoreleasepool {
            memScoped {
                val bufVar = alloc<CVPixelBufferRefVar>()
                val pool = adp.pixelBufferPool
                val status = if (pool != null) {
                    CVPixelBufferPoolCreatePixelBuffer(null, pool, bufVar.ptr)
                } else {
                    CVPixelBufferCreate(
                        allocator = null,
                        width = width.toULong(),
                        height = height.toULong(),
                        pixelFormatType = kCVPixelFormatType_32BGRA,
                        pixelBufferAttributes = null,
                        pixelBufferOut = bufVar.ptr,
                    )
                }
                if (status != kCVReturnSuccess) return@memScoped false
                val pixelBuffer: CVPixelBufferRef = bufVar.value ?: return@memScoped false
                try {
                    CVPixelBufferLockBaseAddress(pixelBuffer, 0u)
                    try {
                        val baseAddr = CVPixelBufferGetBaseAddress(pixelBuffer)?.reinterpret<UByteVar>()
                        val bytesPerRow = CVPixelBufferGetBytesPerRow(pixelBuffer).toInt()
                        if (baseAddr != null && bytesPerRow >= width * 4) {
                            val bgraRow = ByteArray(width * 4)
                            for (y in 0 until height) {
                                val srcOff = y * width * 4
                                for (x in 0 until width) {
                                    val s = srcOff + x * 4
                                    val d = x * 4
                                    bgraRow[d + 0] = rgba[s + 2]
                                    bgraRow[d + 1] = rgba[s + 1]
                                    bgraRow[d + 2] = rgba[s + 0]
                                    bgraRow[d + 3] = rgba[s + 3]
                                }
                                val copyLen = min(bytesPerRow, width * 4)
                                bgraRow.usePinned { pinned ->
                                    memcpy(baseAddr + y * bytesPerRow, pinned.addressOf(0), copyLen.toULong())
                                }
                            }
                        }
                    } finally {
                        CVPixelBufferUnlockBaseAddress(pixelBuffer, 0u)
                    }
                    val pts = CMTimeMake(frameIndex, fps)
                    val appended = adp.appendPixelBuffer(pixelBuffer, withPresentationTime = pts)
                    if (appended) {
                        frameIndex += 1
                    }
                    appended
                } finally {
                    CVPixelBufferRelease(pixelBuffer)
                }
            }
        }
    }

    /** Annule l'encodage en cours, libère les références et supprime le fichier partiel. */
    fun cancel() {
        if (cancelled || finished) return
        cancelled = true
        input?.markAsFinished()
        writer?.cancelWriting()
        releaseHandles()
        NSFileManager.defaultManager.removeItemAtPath(outputPath, error = null)
    }

    fun finish(onComplete: (Boolean) -> Unit) {
        if (cancelled || finished) {
            onComplete(false)
            return
        }
        val w = writer ?: run {
            releaseHandles()
            onComplete(false)
            return
        }
        finished = true
        input?.markAsFinished()
        w.finishWritingWithCompletionHandler {
            val ok = !cancelled && w.status == AVAssetWriterStatusCompleted
            releaseHandles()
            onComplete(ok)
        }
    }

    private fun releaseHandles() {
        adaptor = null
        input = null
        writer = null
    }

    companion object {
        private const val POLL_INTERVAL_US: UInt = 2000u
        private const val POLL_INTERVAL_MS: Long = 2L
        private const val MAX_BACKPRESSURE_POLLS: Int = 2500
    }
}
