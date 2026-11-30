package fr.pilmil.esquisse.timelapse

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.nio.ByteBuffer
import kotlin.math.abs

class RgbaToYuvConverterTest {

    @Test
    fun knownColorsConvertWithinTolerance() {
        // Noir pur (0, 0, 0) -> BT.601 limité (16, 128, 128)
        val black = RgbaToYuvConverter.rgbToYuvPixel(0, 0, 0)
        assertWithin2(16, black[0])
        assertWithin2(128, black[1])
        assertWithin2(128, black[2])

        // Blanc pur (255, 255, 255) -> BT.601 limité (235, 128, 128)
        val white = RgbaToYuvConverter.rgbToYuvPixel(255, 255, 255)
        assertWithin2(235, white[0])
        assertWithin2(128, white[1])
        assertWithin2(128, white[2])

        // Rouge pur (255, 0, 0) -> BT.601 limité (81, 90, 240)
        val red = RgbaToYuvConverter.rgbToYuvPixel(255, 0, 0)
        assertWithin2(81, red[0])
        assertWithin2(90, red[1])
        assertWithin2(240, red[2])
    }

    @Test
    fun alignTo16RoundsDownAndEnforcesMinimum16() {
        assertEquals(16, RgbaToYuvConverter.alignTo16(1))
        assertEquals(16, RgbaToYuvConverter.alignTo16(15))
        assertEquals(16, RgbaToYuvConverter.alignTo16(16))
        assertEquals(96, RgbaToYuvConverter.alignTo16(100))
        assertEquals(1440, RgbaToYuvConverter.alignTo16(1448))
        assertEquals(1920, RgbaToYuvConverter.alignTo16(1920))
    }

    @Test
    fun convertsPlanarAndSemiPlanarFramesWithCroppingAndStrides() {
        val srcW = 18
        val srcH = 18
        val dstW = RgbaToYuvConverter.alignTo16(srcW)
        val dstH = RgbaToYuvConverter.alignTo16(srcH)
        assertEquals(16, dstW)
        assertEquals(16, dstH)

        // Remplit l'image source en rouge pur RGBA8
        val rgba = ByteArray(srcW * srcH * 4)
        for (i in 0 until srcW * srcH) {
            rgba[i * 4] = 255.toByte()
            rgba[i * 4 + 1] = 0
            rgba[i * 4 + 2] = 0
            rgba[i * 4 + 3] = 255.toByte()
        }

        // Test semi-planar (NV12) avec padding de ligne sur Y et UV
        val yRowStride = 24
        val uvRowStride = 24
        val yBuf = ByteBuffer.allocate(yRowStride * dstH)
        val uvBuf = ByteBuffer.allocate(uvRowStride * (dstH / 2))
        val uView = uvBuf.duplicate().apply { position(0) }.slice()
        val vView = uvBuf.duplicate().apply { position(1) }.slice()

        RgbaToYuvConverter.convertRgbaToYuv420Planes(
            rgba = rgba,
            srcWidth = srcW,
            srcHeight = srcH,
            dstWidth = dstW,
            dstHeight = dstH,
            yBuf = yBuf,
            yRowStride = yRowStride,
            yPixelStride = 1,
            uBuf = uView,
            uRowStride = uvRowStride,
            uPixelStride = 2,
            vBuf = vView,
            vRowStride = uvRowStride,
            vPixelStride = 2,
        )

        // Vérifie chaque pixel Y et chaque paire (U, V) dans la zone active
        for (y in 0 until dstH) {
            for (x in 0 until dstW) {
                val yVal = yBuf.get(y * yRowStride + x).toInt() and 0xFF
                assertWithin2(81, yVal)
            }
        }
        for (by in 0 until dstH / 2) {
            for (bx in 0 until dstW / 2) {
                val uVal = uvBuf.get(by * uvRowStride + bx * 2).toInt() and 0xFF
                val vVal = uvBuf.get(by * uvRowStride + bx * 2 + 1).toInt() and 0xFF
                assertWithin2(90, uVal)
                assertWithin2(240, vVal)
            }
        }
    }

    @Test
    fun benchmark448x720RgbaToYuv420() {
        val w = 448
        val h = 720
        val rgba = ByteArray(w * h * 4)
        for (i in 0 until w * h) {
            rgba[i * 4] = ((i * 37) and 0xFF).toByte()
            rgba[i * 4 + 1] = ((i * 73 + 50) and 0xFF).toByte()
            rgba[i * 4 + 2] = ((i * 19 + 120) and 0xFF).toByte()
            rgba[i * 4 + 3] = 255.toByte()
        }
        val ySize = w * h
        val directBuf = ByteBuffer.allocateDirect(ySize * 3 / 2)
        val ySlice = directBuf.duplicate().apply { position(0) }.slice()
        val uSlice = directBuf.duplicate().apply { position(ySize) }.slice()
        val vSlice = directBuf.duplicate().apply { position(ySize + 1) }.slice()
        val yRowScratch = ByteArray(w)

        repeat(15) {
            RgbaToYuvConverter.convertRgbaToYuv420Planes(
                rgba = rgba,
                srcWidth = w,
                srcHeight = h,
                dstWidth = w,
                dstHeight = h,
                yBuf = ySlice,
                yRowStride = w,
                yPixelStride = 1,
                uBuf = uSlice,
                uRowStride = w,
                uPixelStride = 2,
                vBuf = vSlice,
                vRowStride = w,
                vPixelStride = 2,
                yRowScratch = yRowScratch,
            )
        }

        val iterations = 60
        val t0 = System.nanoTime()
        repeat(iterations) {
            RgbaToYuvConverter.convertRgbaToYuv420Planes(
                rgba = rgba,
                srcWidth = w,
                srcHeight = h,
                dstWidth = w,
                dstHeight = h,
                yBuf = ySlice,
                yRowStride = w,
                yPixelStride = 1,
                uBuf = uSlice,
                uRowStride = w,
                uPixelStride = 2,
                vBuf = vSlice,
                vRowStride = w,
                vPixelStride = 2,
                yRowScratch = yRowScratch,
            )
        }
        val elapsedMs = (System.nanoTime() - t0) / 1_000_000.0
        val perFrameMs = elapsedMs / iterations
        println(
            "=== BENCH RGBA->YUV Kotlin 448x720 === " +
                String.format("%.3f ms/image (%.1f ms pour 304 images)", perFrameMs, perFrameMs * 304.0),
        )
        assertTrue(perFrameMs > 0.0)
    }

    private fun assertWithin2(expected: Int, actual: Int) {
        assertTrue(
            "Attendu $expected ± 2, obtenu $actual",
            abs(expected - actual) <= 2,
        )
    }
}
