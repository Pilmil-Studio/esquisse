package fr.pilmil.esquisse.prefs

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder

class BrushTipImporterTest {

    @Test
    fun decodeGbrV2GrayscaleProducesCustomBrush() {
        val nameBytes = "Fusain Test\u0000".toByteArray(Charsets.UTF_8)
        val headerSize = 28 + nameBytes.size
        val w = 16
        val h = 8
        val buf = ByteBuffer.allocate(headerSize + w * h).order(ByteOrder.BIG_ENDIAN)
        buf.putInt(headerSize)
        buf.putInt(2) // version 2
        buf.putInt(w)
        buf.putInt(h)
        buf.putInt(1) // 1 bpp grayscale
        buf.putInt(0x47494D50) // "GIMP"
        buf.putInt(25) // spacing
        buf.put(nameBytes)
        for (i in 0 until w * h) {
            buf.put(if (i % 2 == 0) 240.toByte() else 120.toByte())
        }

        val mask = BrushTipImporter.decodeGbr(buf.array())
        assertNotNull(mask)
        assertEquals("Fusain Test", mask!!.name)
        assertEquals(w, mask.width)
        assertEquals(h, mask.height)

        val brush = BrushTipImporter.importFromBytes(buf.array(), "fallback.gbr")
        assertTrue(CustomBrushStore.isValidBasePreset(checkNotNull(brush).basePresetId))
        assertNotNull(brush)
        assertEquals("Fusain Test", brush!!.name)
        assertEquals(0.5f, brush.adjustment.fixedAspect!!, 0.05f)
    }

    @Test
    fun invalidBytesReturnNull() {
        assertNull(BrushTipImporter.decodeGbr(byteArrayOf(1, 2, 3, 4)))
    }
}
