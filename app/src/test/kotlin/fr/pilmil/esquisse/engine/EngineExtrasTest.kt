package fr.pilmil.esquisse.engine

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class EngineExtrasTest {

    private fun ByteArray.u(i: Int) = this[i].toInt() and 0xFF

    @Test
    fun `identity curve gives an identity table`() {
        val lut = ToneCurve().lut()
        assertEquals(256, lut.size)
        for (i in 0..255) assertEquals(i, lut.u(i))
        assertTrue(ToneCurve().isIdentity)
    }

    @Test
    fun `curve keeps its ends and stays monotone`() {
        val lut = ToneCurve(shadows = 0.1f, mids = 0.3f, highlights = 0.6f).lut()
        assertEquals(0, lut.u(0))
        assertEquals(255, lut.u(255))
        assertTrue(lut.u(128) < 128)
        for (i in 1..255) assertTrue(lut.u(i) >= lut.u(i - 1))
    }

    @Test
    fun `table is read back to the same curve within one step`() {
        val curve = ToneCurve(shadows = 0.1f, mids = 0.3f, highlights = 0.6f)
        val back = ToneCurve.fromLut(curve.lut())
        assertEquals(curve.shadows, back.shadows, 0.01f)
        assertEquals(curve.mids, back.mids, 0.01f)
        assertEquals(curve.highlights, back.highlights, 0.01f)
    }

    @Test
    fun `default adjustments change nothing`() {
        assertTrue(AdjustV2().isIdentity)
        assertTrue(AdjustV2(radialCx = 120f, radialCy = 80f, motionAngleDeg = 30f).isIdentity)
        assertFalse(AdjustV2(hueDeg = 5f).isIdentity)
        assertFalse(AdjustV2(gradientMapEnabled = true).isIdentity)
        assertFalse(AdjustV2(lumaCurve = ToneCurve(shadows = 0.3f)).isIdentity)
        assertFalse(AdjustV2(balance = ColorBalance(mids = Rgb(r = 0.2f))).isIdentity)
    }

    @Test
    fun `an identity table reads back as identity`() {
        assertTrue(AdjustV2.unpack(AdjustV2().pack()).isIdentity)
    }

    @Test
    fun `packed defaults carry identity tables and the expected layout`() {
        val p = AdjustV2(balance = ColorBalance(shadows = Rgb(0.1f, 0.2f, 0.3f)), halftonePx = 8f).pack()
        assertEquals(PackedAdjust.FLOATS, p.floats.size)
        assertEquals(PackedAdjust.LUT_BYTES, p.luts.size)
        assertEquals(0.1f, p.floats[5], 0f)
        assertEquals(0.3f, p.floats[7], 0f)
        assertEquals(8f, p.floats[21], 0f)
        for (channel in 0 until 4) for (i in 0..255) assertEquals(i, p.luts.u(channel * 256 + i))
    }

    @Test
    fun `adjustments survive a pack and unpack`() {
        val a = AdjustV2(
            hueDeg = 30f,
            saturation = -20f,
            blurPx = 4f,
            lumaCurve = ToneCurve(0.1f, 0.3f, 0.6f),
            balance = ColorBalance(highlights = Rgb(-0.5f, 0f, 0.25f)),
            gradientMapEnabled = true,
            gradientColor0 = 0xFF102030.toInt(),
            gradientColor1 = 0xFFF0E0D0.toInt(),
            motionBlurPx = 12f,
            motionAngleDeg = 45f,
            radialBlurPx = 6f,
            radialCx = 300f,
            radialCy = 200f,
            sharpen = 1.5f,
            grain = 0.4f,
            halftonePx = 10f,
        )
        val first = a.pack()
        val b = AdjustV2.unpack(first)
        assertEquals(a.copy(lumaCurve = b.lumaCurve), b)
        assertEquals(a.lumaCurve.mids, b.lumaCurve.mids, 0.01f)
        val second = b.pack()
        assertArrayEquals(first.floats, second.floats, 0f)
        assertArrayEquals(first.ints, second.ints)
        for (i in first.luts.indices) assertTrue(kotlin.math.abs(first.luts.u(i) - second.luts.u(i)) <= 2)
    }

    @Test
    fun `neutral dynamics send the preset values`() {
        val d = BrushDynamics.NEUTRAL
        assertTrue(d.isNeutral)
        assertFalse(d.copy(hueJitter = 0.2f).isNeutral)
        assertFalse(d.copy(bitmapTipId = 0).isNeutral)
        assertEquals(26, d.floats().size)
        assertEquals(1f, d.floats()[8], 0f)
        assertEquals(1f, d.floats()[10], 0f)
        assertArrayEquals(intArrayOf(-1, -1, -1, 0, 0, 0), d.ints())
    }

    @Test
    fun `dynamics are packed in the order the JNI reads`() {
        val d = BrushDynamics(hueJitter = 0.1f, contourNoise = 0.7f, pressureGamma = 0.5f, dualTipShape = 2, bitmapTipId = 4)
        assertEquals(0.1f, d.floats()[3], 0f)
        assertEquals(0.7f, d.floats()[7], 0f)
        assertEquals(0.5f, d.floats()[10], 0f)
        assertArrayEquals(intArrayOf(-1, 2, 4, 0, 0, 0), d.ints())
        val studio = BrushDynamics(liftTaper = 0.4f, spectralMix = true, wetEvolve = true)
        assertEquals(0.4f, studio.floats()[25], 0f)
        assertArrayEquals(intArrayOf(-1, -1, -1, 1, 0, 1), studio.ints())
    }

    @Test
    fun `text is cut on a character boundary under the buffer size`() {
        assertEquals("abc", TextLayerRules.clampText("abc"))
        assertEquals(1023, TextLayerRules.clampText("a".repeat(2000)).length)
        val accents = "é".repeat(400)
        assertEquals(accents, TextLayerRules.clampText(accents))
        assertEquals(511, TextLayerRules.clampText("é".repeat(600)).length)
        val cut = TextLayerRules.clampText("😀".repeat(300))
        assertEquals(1020, cut.toByteArray(Charsets.UTF_8).size)
        assertEquals(510, cut.length)
    }
}
