package fr.pilmil.esquisse.timelapse

import android.content.Context
import android.content.Intent
import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.media.MediaFormat
import android.media.MediaMuxer
import androidx.core.content.FileProvider
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.EsquisseFiles
import java.io.File
import java.nio.ByteBuffer
import java.util.concurrent.CancellationException
import kotlin.math.min

/**
 * Source séquentielle d'images RGBA8 pour l'encodeur timelapse.
 */
interface TimelapseFrameSource {
    val width: Int
    val height: Int

    /**
     * Remplit [out] (taille `width * height * 4` octets RGBA8) avec la prochaine image.
     * @return `false` lorsqu'il n'y a plus d'images.
     */
    fun next(out: ByteArray): Boolean
}

data class TimelapseProgress(
    val encodedFrames: Int,
    val totalFrames: Int?,
)

/**
 * Conversion RGBA8 -> YUV 4:2:0 (BT.601 plage limitée) sans dépendance Android,
 * utilisable directement en tests unitaires JVM.
 */
object RgbaToYuvConverter {

    /**
     * Ramène une dimension à un multiple de 16 (minimum 16).
     */
    fun alignTo16(dimension: Int): Int {
        if (dimension < 16) return 16
        return (dimension / 16) * 16
    }

    /**
     * Convertit un pixel RGB (0..255) en triplet (Y, U, V) BT.601 plage limitée.
     * - Noir (0, 0, 0) -> (16, 128, 128)
     * - Blanc (255, 255, 255) -> (235, 128, 128)
     * - Rouge pur (255, 0, 0) -> (82, 90, 240)
     */
    fun rgbToYuvPixel(r: Int, g: Int, b: Int): IntArray = intArrayOf(
        computeY(r, g, b),
        computeU(r, g, b),
        computeV(r, g, b),
    )

    fun computeY(r: Int, g: Int, b: Int): Int =
        (((66 * r + 129 * g + 25 * b + 128) shr 8) + 16).coerceIn(16, 235)

    fun computeU(r: Int, g: Int, b: Int): Int =
        (((-38 * r - 74 * g + 112 * b + 128) shr 8) + 128).coerceIn(16, 240)

    fun computeV(r: Int, g: Int, b: Int): Int =
        (((112 * r - 94 * g - 18 * b + 128) shr 8) + 128).coerceIn(16, 240)

    /**
     * Écrit une image RGBA8 ([srcWidth] × [srcHeight]) dans les trois plans Y, U, V
     * de dimensions ([dstWidth] × [dstHeight]), en respectant `rowStride` et `pixelStride`.
     */
    fun convertRgbaToYuv420Planes(
        rgba: ByteArray,
        srcWidth: Int,
        srcHeight: Int,
        dstWidth: Int,
        dstHeight: Int,
        yBuf: ByteBuffer,
        yRowStride: Int,
        yPixelStride: Int,
        uBuf: ByteBuffer,
        uRowStride: Int,
        uPixelStride: Int,
        vBuf: ByteBuffer,
        vRowStride: Int,
        vPixelStride: Int,
        yRowScratch: ByteArray = ByteArray(dstWidth),
    ) {
        val srcRowBytes = srcWidth * 4
        val yBase = yBuf.position()
        val uBase = uBuf.position()
        val vBase = vBuf.position()

        // Plan Y (pleine résolution)
        val activeW = min(srcWidth, dstWidth)
        val activeH = min(srcHeight, dstHeight)
        for (y in 0 until dstHeight) {
            if (y < activeH) {
                val rowOff = y * srcRowBytes
                if (yPixelStride == 1) {
                    var idx = rowOff
                    for (x in 0 until activeW) {
                        val r = rgba[idx].toInt() and 0xFF
                        val g = rgba[idx + 1].toInt() and 0xFF
                        val b = rgba[idx + 2].toInt() and 0xFF
                        yRowScratch[x] = computeY(r, g, b).toByte()
                        idx += 4
                    }
                    for (x in activeW until dstWidth) {
                        yRowScratch[x] = 16.toByte()
                    }
                    yBuf.position(yBase + y * yRowStride)
                    yBuf.put(yRowScratch, 0, dstWidth)
                } else {
                    var idx = rowOff
                    val dstRowOff = yBase + y * yRowStride
                    for (x in 0 until activeW) {
                        val r = rgba[idx].toInt() and 0xFF
                        val g = rgba[idx + 1].toInt() and 0xFF
                        val b = rgba[idx + 2].toInt() and 0xFF
                        yBuf.put(dstRowOff + x * yPixelStride, computeY(r, g, b).toByte())
                        idx += 4
                    }
                    for (x in activeW until dstWidth) {
                        yBuf.put(dstRowOff + x * yPixelStride, 16.toByte())
                    }
                }
            } else {
                for (x in 0 until dstWidth) {
                    yBuf.put(yBase + y * yRowStride + x * yPixelStride, 16.toByte())
                }
            }
        }
        yBuf.position(yBase)

        // Plans U et V (sous-échantillonnage 2x2)
        val halfW = dstWidth / 2
        val halfH = dstHeight / 2
        for (by in 0 until halfH) {
            val sy0 = by * 2
            val sy1 = sy0 + 1
            val uDstRow = uBase + by * uRowStride
            val vDstRow = vBase + by * vRowStride
            for (bx in 0 until halfW) {
                val sx0 = bx * 2
                val sx1 = sx0 + 1
                var rSum = 0
                var gSum = 0
                var bSum = 0
                var count = 0

                if (sy0 < srcHeight && sx0 < srcWidth) {
                    val i00 = sy0 * srcRowBytes + sx0 * 4
                    rSum += rgba[i00].toInt() and 0xFF
                    gSum += rgba[i00 + 1].toInt() and 0xFF
                    bSum += rgba[i00 + 2].toInt() and 0xFF
                    count++
                }
                if (sy0 < srcHeight && sx1 < srcWidth) {
                    val i01 = sy0 * srcRowBytes + sx1 * 4
                    rSum += rgba[i01].toInt() and 0xFF
                    gSum += rgba[i01 + 1].toInt() and 0xFF
                    bSum += rgba[i01 + 2].toInt() and 0xFF
                    count++
                }
                if (sy1 < srcHeight && sx0 < srcWidth) {
                    val i10 = sy1 * srcRowBytes + sx0 * 4
                    rSum += rgba[i10].toInt() and 0xFF
                    gSum += rgba[i10 + 1].toInt() and 0xFF
                    bSum += rgba[i10 + 2].toInt() and 0xFF
                    count++
                }
                if (sy1 < srcHeight && sx1 < srcWidth) {
                    val i11 = sy1 * srcRowBytes + sx1 * 4
                    rSum += rgba[i11].toInt() and 0xFF
                    gSum += rgba[i11 + 1].toInt() and 0xFF
                    bSum += rgba[i11 + 2].toInt() and 0xFF
                    count++
                }

                val uVal: Int
                val vVal: Int
                if (count > 0) {
                    val halfCount = count / 2
                    val rAvg = (rSum + halfCount) / count
                    val gAvg = (gSum + halfCount) / count
                    val bAvg = (bSum + halfCount) / count
                    uVal = computeU(rAvg, gAvg, bAvg)
                    vVal = computeV(rAvg, gAvg, bAvg)
                } else {
                    uVal = 128
                    vVal = 128
                }
                uBuf.put(uDstRow + bx * uPixelStride, uVal.toByte())
                vBuf.put(vDstRow + bx * vPixelStride, vVal.toByte())
            }
        }
    }
}

/**
 * Encodeur MP4 local (H.264 via [MediaCodec] et [MediaMuxer]) à partir d'un [TimelapseFrameSource].
 */
class TimelapseEncoder {

    /**
     * Encode le timelapse dans un fichier temporaire sous `cacheDir/exports/` prêt au partage.
     * Supprime automatiquement le fichier si l'opération est annulée ou échoue.
     */
    fun encodeToCacheMp4(
        context: Context,
        source: TimelapseFrameSource,
        fileNamePrefix: String = "timelapse",
        fps: Int = DEFAULT_FPS,
        totalFramesHint: Int? = null,
        isCancelled: () -> Boolean = { false },
        onProgress: (TimelapseProgress) -> Unit = {},
    ): File {
        val exportDir = File(context.cacheDir, EXPORT_CACHE_SUBDIR).apply { mkdirs() }
        val safePrefix = fileNamePrefix.trim()
            .replace(Regex("[^A-Za-z0-9_-]"), "_")
            .ifEmpty { "timelapse" }
        val outFile = File.createTempFile("${safePrefix}_", ".mp4", exportDir)
        try {
            encode(
                source = source,
                outputFile = outFile,
                fps = fps,
                totalFramesHint = totalFramesHint,
                isCancelled = isCancelled,
                onProgress = onProgress,
            )
            return outFile
        } catch (t: Throwable) {
            outFile.delete()
            throw t
        }
    }

    /**
     * Encode les images RGBA8 de [source] vers [outputFile] en MP4 H.264 à [fps] images/s.
     */
    fun encode(
        source: TimelapseFrameSource,
        outputFile: File,
        fps: Int = DEFAULT_FPS,
        totalFramesHint: Int? = null,
        isCancelled: () -> Boolean = { false },
        onProgress: (TimelapseProgress) -> Unit = {},
    ) {
        require(source.width > 0 && source.height > 0) { "Dimensions de source invalides" }
        require(fps in 1..120) { "Fréquence d'images invalide : $fps" }

        val encW = RgbaToYuvConverter.alignTo16(source.width)
        val encH = RgbaToYuvConverter.alignTo16(source.height)
        val selection = selectAvcEncoderAndColorFormat(encW, encH)

        val format = MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_AVC, encW, encH).apply {
            setInteger(MediaFormat.KEY_COLOR_FORMAT, selection.colorFormat)
            setInteger(MediaFormat.KEY_BIT_RATE, computeBitrate(encW, encH, fps))
            setInteger(MediaFormat.KEY_FRAME_RATE, fps)
            setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 1)
        }

        outputFile.parentFile?.mkdirs()

        var codec: MediaCodec? = null
        var muxer: MediaMuxer? = null
        var muxerStarted = false
        var trackIndex = -1

        try {
            val activeCodec = MediaCodec.createByCodecName(selection.codecName)
            codec = activeCodec
            activeCodec.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            activeCodec.start()

            val activeMuxer = MediaMuxer(
                outputFile.absolutePath,
                MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4,
            )
            muxer = activeMuxer

            val bufferInfo = MediaCodec.BufferInfo()
            val rgbaBuffer = ByteArray(source.width * source.height * 4)
            val yRowScratch = ByteArray(encW)
            var frameIndex = 0
            var eosSent = false

            fun drain(endOfStream: Boolean) {
                while (true) {
                    val outIdx = activeCodec.dequeueOutputBuffer(bufferInfo, DEQUEUE_TIMEOUT_US)
                    when {
                        outIdx == MediaCodec.INFO_TRY_AGAIN_LATER -> {
                            if (!endOfStream) break
                        }
                        outIdx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED -> {
                            check(!muxerStarted) { "Format de sortie modifié deux fois" }
                            trackIndex = activeMuxer.addTrack(activeCodec.outputFormat)
                            activeMuxer.start()
                            muxerStarted = true
                        }
                        outIdx >= 0 -> {
                            val encodedBuf = activeCodec.getOutputBuffer(outIdx)
                            if (encodedBuf != null) {
                                val isConfig =
                                    (bufferInfo.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0
                                if (!isConfig && bufferInfo.size > 0 && muxerStarted) {
                                    encodedBuf.position(bufferInfo.offset)
                                    encodedBuf.limit(bufferInfo.offset + bufferInfo.size)
                                    activeMuxer.writeSampleData(trackIndex, encodedBuf, bufferInfo)
                                }
                            }
                            activeCodec.releaseOutputBuffer(outIdx, false)
                            if ((bufferInfo.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) {
                                break
                            }
                        }
                    }
                }
            }

            while (true) {
                if (isCancelled()) {
                    throw CancellationException("Encodage timelapse annulé")
                }
                val hasNext = source.next(rgbaBuffer)
                if (!hasNext) break

                val ptsUs = frameIndex * 1_000_000L / fps
                var queued = false
                while (!queued) {
                    if (isCancelled()) {
                        throw CancellationException("Encodage timelapse annulé")
                    }
                    val inIdx = activeCodec.dequeueInputBuffer(DEQUEUE_TIMEOUT_US)
                    if (inIdx >= 0) {
                        val queuedSize = fillInputBuffer(
                            codec = activeCodec,
                            inputIndex = inIdx,
                            colorFormat = selection.colorFormat,
                            rgba = rgbaBuffer,
                            srcW = source.width,
                            srcH = source.height,
                            encW = encW,
                            encH = encH,
                            yRowScratch = yRowScratch,
                        )
                        activeCodec.queueInputBuffer(inIdx, 0, queuedSize, ptsUs, 0)
                        queued = true
                    } else {
                        drain(endOfStream = false)
                    }
                }

                frameIndex++
                onProgress(TimelapseProgress(encodedFrames = frameIndex, totalFrames = totalFramesHint))
                drain(endOfStream = false)
            }

            if (frameIndex == 0) {
                error("Aucune image fournie pour encoder le timelapse")
            }

            val eosPtsUs = frameIndex * 1_000_000L / fps
            while (!eosSent) {
                if (isCancelled()) {
                    throw CancellationException("Encodage timelapse annulé")
                }
                val inIdx = activeCodec.dequeueInputBuffer(DEQUEUE_TIMEOUT_US)
                if (inIdx >= 0) {
                    activeCodec.queueInputBuffer(
                        inIdx,
                        0,
                        0,
                        eosPtsUs,
                        MediaCodec.BUFFER_FLAG_END_OF_STREAM,
                    )
                    eosSent = true
                } else {
                    drain(endOfStream = false)
                }
            }
            drain(endOfStream = true)
        } catch (t: Throwable) {
            outputFile.delete()
            throw t
        } finally {
            runCatching { codec?.stop() }
            runCatching { codec?.release() }
            if (muxerStarted) {
                runCatching { muxer?.stop() }
            }
            runCatching { muxer?.release() }
        }
    }

    /** Désactivé au premier échec du chemin natif (bibliothèque absente, plans inadaptés). */
    private var nativeYuvEnabled = true

    /** Conversion en C++ si possible (sans allocation), sinon version Kotlin. */
    private fun convertFrame(
        rgba: ByteArray,
        srcW: Int,
        srcH: Int,
        encW: Int,
        encH: Int,
        yBuf: ByteBuffer,
        yRowStride: Int,
        yPixelStride: Int,
        uBuf: ByteBuffer,
        uRowStride: Int,
        uPixelStride: Int,
        vBuf: ByteBuffer,
        vRowStride: Int,
        vPixelStride: Int,
        yRowScratch: ByteArray,
    ) {
        if (nativeYuvEnabled) {
            val done = try {
                EsquisseFiles.rgbaToYuv420(
                    rgba, srcW, srcH, encW, encH,
                    yBuf, yBuf.position(), yRowStride, yPixelStride,
                    uBuf, uBuf.position(), uRowStride, uPixelStride,
                    vBuf, vBuf.position(), vRowStride, vPixelStride,
                )
            } catch (_: LinkageError) {
                false
            }
            if (done) return
            nativeYuvEnabled = false
        }
        RgbaToYuvConverter.convertRgbaToYuv420Planes(
            rgba = rgba,
            srcWidth = srcW,
            srcHeight = srcH,
            dstWidth = encW,
            dstHeight = encH,
            yBuf = yBuf,
            yRowStride = yRowStride,
            yPixelStride = yPixelStride,
            uBuf = uBuf,
            uRowStride = uRowStride,
            uPixelStride = uPixelStride,
            vBuf = vBuf,
            vRowStride = vRowStride,
            vPixelStride = vPixelStride,
            yRowScratch = yRowScratch,
        )
    }

    private fun fillInputBuffer(
        codec: MediaCodec,
        inputIndex: Int,
        colorFormat: Int,
        rgba: ByteArray,
        srcW: Int,
        srcH: Int,
        encW: Int,
        encH: Int,
        yRowScratch: ByteArray,
    ): Int {
        if (colorFormat == MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible) {
            val image = runCatching { codec.getInputImage(inputIndex) }.getOrNull()
            if (image != null) {
                try {
                    val planes = image.planes
                    convertFrame(
                        rgba = rgba,
                        srcW = srcW,
                        srcH = srcH,
                        encW = encW,
                        encH = encH,
                        yBuf = planes[0].buffer,
                        yRowStride = planes[0].rowStride,
                        yPixelStride = planes[0].pixelStride,
                        uBuf = planes[1].buffer,
                        uRowStride = planes[1].rowStride,
                        uPixelStride = planes[1].pixelStride,
                        vBuf = planes[2].buffer,
                        vRowStride = planes[2].rowStride,
                        vPixelStride = planes[2].pixelStride,
                        yRowScratch = yRowScratch,
                    )
                } finally {
                    image.close()
                }
                return codec.getInputBuffer(inputIndex)?.capacity() ?: (encW * encH * 3 / 2)
            }
        }

        val inputBuf = codec.getInputBuffer(inputIndex)
            ?: error("Tampon d'entrée MediaCodec indisponible")
        inputBuf.clear()
        val ySize = encW * encH
        @Suppress("DEPRECATION")
        val isSemiPlanar =
            colorFormat == MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420SemiPlanar ||
                colorFormat == MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420PackedSemiPlanar

        val ySlice = inputBuf.duplicate().apply { position(0) }.slice()
        val uSlice: ByteBuffer
        val vSlice: ByteBuffer
        val uvRowStride: Int
        val uvPixelStride: Int
        if (isSemiPlanar) {
            uSlice = inputBuf.duplicate().apply { position(ySize) }.slice()
            vSlice = inputBuf.duplicate().apply { position(ySize + 1) }.slice()
            uvRowStride = encW
            uvPixelStride = 2
        } else {
            val quarter = ySize / 4
            uSlice = inputBuf.duplicate().apply { position(ySize) }.slice()
            vSlice = inputBuf.duplicate().apply { position(ySize + quarter) }.slice()
            uvRowStride = encW / 2
            uvPixelStride = 1
        }

        convertFrame(
            rgba = rgba,
            srcW = srcW,
            srcH = srcH,
            encW = encW,
            encH = encH,
            yBuf = ySlice,
            yRowStride = encW,
            yPixelStride = 1,
            uBuf = uSlice,
            uRowStride = uvRowStride,
            uPixelStride = uvPixelStride,
            vBuf = vSlice,
            vRowStride = uvRowStride,
            vPixelStride = uvPixelStride,
            yRowScratch = yRowScratch,
        )
        return ySize * 3 / 2
    }

    private fun selectAvcEncoderAndColorFormat(width: Int, height: Int): EncoderSelection {
        val codecList = MediaCodecList(MediaCodecList.REGULAR_CODECS)
        var best: EncoderSelection? = null

        for (info in codecList.codecInfos) {
            if (!info.isEncoder) continue
            val supportsAvc = info.supportedTypes.any {
                it.equals(MediaFormat.MIMETYPE_VIDEO_AVC, ignoreCase = true)
            }
            if (!supportsAvc) continue

            val caps = runCatching {
                info.getCapabilitiesForType(MediaFormat.MIMETYPE_VIDEO_AVC)
            }.getOrNull() ?: continue

            val videoCaps = caps.videoCapabilities
            if (videoCaps != null && !videoCaps.isSizeSupported(width, height)) continue

            val chosenColor = PREFERRED_COLOR_FORMATS.firstOrNull { preferred ->
                caps.colorFormats.any { it == preferred }
            } ?: continue

            val candidate = EncoderSelection(
                codecName = info.name,
                colorFormat = chosenColor,
                hardwareAccelerated = info.isHardwareAccelerated,
                colorPriority = PREFERRED_COLOR_FORMATS.indexOf(chosenColor),
            )
            if (best == null || candidate.isBetterThan(best)) {
                best = candidate
            }
        }

        return best ?: error("Aucun encodeur H.264 YUV420 disponible")
    }

    private data class EncoderSelection(
        val codecName: String,
        val colorFormat: Int,
        val hardwareAccelerated: Boolean,
        val colorPriority: Int,
    ) {
        fun isBetterThan(other: EncoderSelection): Boolean {
            if (hardwareAccelerated != other.hardwareAccelerated) return hardwareAccelerated
            return colorPriority < other.colorPriority
        }
    }

    companion object {
        const val DEFAULT_FPS: Int = 12
        const val EXPORT_CACHE_SUBDIR: String = "exports"
        private const val DEQUEUE_TIMEOUT_US: Long = 10_000L

        @Suppress("DEPRECATION")
        private val PREFERRED_COLOR_FORMATS: List<Int> = listOf(
            MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible,
            MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420SemiPlanar,
            MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Planar,
            MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420PackedSemiPlanar,
            MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420PackedPlanar,
        )

        private fun computeBitrate(width: Int, height: Int, fps: Int): Int {
            val raw = width.toLong() * height.toLong() * fps.toLong() / 4L
            return raw.coerceIn(500_000L, 8_000_000L).toInt()
        }

        /**
         * Construit un [Intent.ACTION_SEND] via [FileProvider] restreint au cache d'export.
         */
        fun createShareIntent(
            context: Context,
            mp4File: File,
            chooserTitle: String = context.getString(R.string.timelapse_share_title),
        ): Intent {
            val authority = "${context.packageName}.fileprovider"
            val uri = FileProvider.getUriForFile(context, authority, mp4File)
            val sendIntent = Intent(Intent.ACTION_SEND).apply {
                type = "video/mp4"
                putExtra(Intent.EXTRA_STREAM, uri)
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
            return Intent.createChooser(sendIntent, chooserTitle).apply {
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
        }
    }
}
