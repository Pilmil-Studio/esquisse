@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class)

package fr.pilmil.esquisse.timelapse

import kotlinx.cinterop.UByteVar
import kotlinx.cinterop.addressOf
import kotlinx.cinterop.alloc
import kotlinx.cinterop.memScoped
import kotlinx.cinterop.plus
import kotlinx.cinterop.ptr
import kotlinx.cinterop.reinterpret
import kotlinx.cinterop.usePinned
import kotlinx.cinterop.value
import platform.AVFoundation.AVAssetWriter
import platform.AVFoundation.AVAssetWriterInput
import platform.AVFoundation.AVAssetWriterInputPixelBufferAdaptor
import platform.AVFoundation.AVFileTypeMPEG4
import platform.AVFoundation.AVVideoCodecKey
import platform.AVFoundation.AVVideoCodecTypeH264
import platform.AVFoundation.AVVideoHeightKey
import platform.AVFoundation.AVVideoWidthKey
import platform.CoreMedia.CMTimeMake
import platform.CoreVideo.CVPixelBufferCreate
import platform.CoreVideo.CVPixelBufferGetBaseAddress
import platform.CoreVideo.CVPixelBufferGetBytesPerRow
import platform.CoreVideo.CVPixelBufferLockBaseAddress
import platform.CoreVideo.CVPixelBufferRefVar
import platform.CoreVideo.CVPixelBufferUnlockBaseAddress
import platform.CoreVideo.kCVPixelBufferPixelFormatTypeKey
import platform.CoreVideo.kCVPixelFormatType_32BGRA
import platform.CoreVideo.kCVReturnSuccess
import platform.Foundation.NSURL
import platform.posix.memcpy
import kotlin.math.min

/**
 * Encodeur vidéo MP4 (H.264) pour l'export de timelapse sur iOS / iPadOS via `AVFoundation`.
 */
class IosTimelapseExporter(
    outputPath: String,
    private val width: Int,
    private val height: Int,
    private val fps: Int = 30,
) {
    private val writer: AVAssetWriter?
    private val input: AVAssetWriterInput?
    private val adaptor: AVAssetWriterInputPixelBufferAdaptor?
    private var frameIndex: Long = 0L

    init {
        val url = NSURL.fileURLWithPath(outputPath)
        val w = AVAssetWriter(uRL = url, fileType = AVFileTypeMPEG4, error = null)
        val settings: Map<Any?, Any?> = mapOf(
            AVVideoCodecKey to AVVideoCodecTypeH264,
            AVVideoWidthKey to width,
            AVVideoHeightKey to height,
        )
        val inp = AVAssetWriterInput(mediaType = platform.AVFoundation.AVMediaTypeVideo, outputSettings = settings)
        inp.expectsMediaDataInRealTime = false
        val pixelAttrs: Map<Any?, Any?> = mapOf(
            kCVPixelBufferPixelFormatTypeKey to kCVPixelFormatType_32BGRA.toInt(),
            platform.CoreVideo.kCVPixelBufferWidthKey to width,
            platform.CoreVideo.kCVPixelBufferHeightKey to height,
        )
        val adp = AVAssetWriterInputPixelBufferAdaptor(
            assetWriterInput = inp,
            sourcePixelBufferAttributes = pixelAttrs,
        )
        if (w.canAddInput(inp)) {
            w.addInput(inp)
            w.startWriting()
            w.startSessionAtSourceTime(CMTimeMake(0L, fps))
            writer = w
            input = inp
            adaptor = adp
        } else {
            writer = null
            input = null
            adaptor = null
        }
    }

    /** Ajoute une image RGBA8 (`width * height * 4` octets) convertie en BGRA dans le pixel buffer. */
    fun appendRgbaFrame(rgba: ByteArray): Boolean {
        val inp = input ?: return false
        val adp = adaptor ?: return false
        if (!inp.readyForMoreMediaData) return false
        if (rgba.size < width * height * 4) return false

        return memScoped {
            val bufVar = alloc<CVPixelBufferRefVar>()
            val status = CVPixelBufferCreate(
                allocator = null,
                width = width.toULong(),
                height = height.toULong(),
                pixelFormatType = kCVPixelFormatType_32BGRA,
                pixelBufferAttributes = null,
                pixelBufferOut = bufVar.ptr,
            )
            if (status != kCVReturnSuccess) return@memScoped false
            val pixelBuffer = bufVar.value ?: return@memScoped false
            CVPixelBufferLockBaseAddress(pixelBuffer, 0u)
            val baseAddr = CVPixelBufferGetBaseAddress(pixelBuffer)?.reinterpret<UByteVar>()
            val bytesPerRow = CVPixelBufferGetBytesPerRow(pixelBuffer).toInt()
            if (baseAddr != null) {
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
            CVPixelBufferUnlockBaseAddress(pixelBuffer, 0u)
            val pts = CMTimeMake(frameIndex, fps)
            frameIndex += 1
            adp.appendPixelBuffer(pixelBuffer, withPresentationTime = pts)
        }
    }

    fun finish(onComplete: (Boolean) -> Unit) {
        val w = writer ?: run {
            onComplete(false)
            return
        }
        input?.markAsFinished()
        w.finishWritingWithCompletionHandler {
            onComplete(w.status == platform.AVFoundation.AVAssetWriterStatusCompleted)
        }
    }
}
