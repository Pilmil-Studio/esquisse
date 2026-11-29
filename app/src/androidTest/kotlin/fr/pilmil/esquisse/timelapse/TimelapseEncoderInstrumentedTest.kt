package fr.pilmil.esquisse.timelapse

import android.media.MediaExtractor
import android.media.MediaFormat
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import kotlin.math.abs

@RunWith(AndroidJUnit4::class)
class TimelapseEncoderInstrumentedTest {

    @Test
    fun encodes30SyntheticFramesToValidMp4At12Fps() {
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        val srcWidth = 326 // volontairement non multiple de 16 -> ramené à 320
        val srcHeight = 240
        val totalFrames = 30

        val source = object : TimelapseFrameSource {
            override val width: Int = srcWidth
            override val height: Int = srcHeight
            private var index = 0

            override fun next(out: ByteArray): Boolean {
                if (index >= totalFrames) return false
                val r = ((index * 8) % 256).toByte()
                val g = ((255 - index * 6) % 256).toByte()
                val b = 96.toByte()
                var p = 0
                while (p < out.size) {
                    out[p] = r
                    out[p + 1] = g
                    out[p + 2] = b
                    out[p + 3] = 255.toByte()
                    p += 4
                }
                index++
                return true
            }
        }

        val progressUpdates = ArrayList<Int>()
        val encoder = TimelapseEncoder()
        val mp4File = encoder.encodeToCacheMp4(
            context = context,
            source = source,
            fileNamePrefix = "test_timelapse",
            fps = TimelapseEncoder.DEFAULT_FPS,
            totalFramesHint = totalFrames,
            onProgress = { progressUpdates.add(it.encodedFrames) },
        )

        try {
            assertTrue(mp4File.isFile && mp4File.length() > 0L)
            assertEquals(totalFrames, progressUpdates.size)
            assertEquals(totalFrames, progressUpdates.last())

            val extractor = MediaExtractor()
            try {
                extractor.setDataSource(mp4File.absolutePath)
                assertEquals(1, extractor.trackCount)

                val trackFormat = extractor.getTrackFormat(0)
                val mime = trackFormat.getString(MediaFormat.KEY_MIME) ?: ""
                assertTrue("MIME attendu video/*, obtenu $mime", mime.startsWith("video/"))
                assertEquals(320, trackFormat.getInteger(MediaFormat.KEY_WIDTH))
                assertEquals(240, trackFormat.getInteger(MediaFormat.KEY_HEIGHT))

                val durationUs = trackFormat.getLong(MediaFormat.KEY_DURATION)
                // 30 images à 12 i/s ≈ 2,5 s (2_500_000 µs)
                assertTrue(
                    "Durée attendue ≈ 2,5 s, obtenue ${durationUs / 1_000_000.0} s",
                    abs(durationUs - 2_500_000L) <= 400_000L,
                )
            } finally {
                extractor.release()
            }
        } finally {
            mp4File.delete()
        }
    }
}
