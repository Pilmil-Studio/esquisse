package fr.pilmil.esquisse.prefs

import fr.pilmil.esquisse.engine.BrushTipBitmap
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class BrushTipStoreTest {

    @get:Rule
    val tmp = TemporaryFolder()

    @Test
    fun `tip file roundtrip`() {
        val tip = BrushTipBitmap(3, 4, 2, ByteArray(8) { it.toByte() })
        val back = BrushTipStore.decode(3, BrushTipStore.encode(tip))
        assertNotNull(back)
        assertEquals(3, back!!.id)
        assertEquals(4, back.width)
        assertEquals(2, back.height)
        assertArrayEquals(tip.alpha, back.alpha)
    }

    @Test
    fun `damaged tip files are refused`() {
        val bytes = BrushTipStore.encode(BrushTipBitmap(0, 4, 2, ByteArray(8)))
        assertNull(BrushTipStore.decode(0, bytes.copyOf(bytes.size - 1)))
        assertNull(BrushTipStore.decode(0, bytes.copyOf(5)))
        val badMagic = bytes.copyOf().also { it[0] = 0 }
        assertNull(BrushTipStore.decode(0, badMagic))
    }

    @Test
    fun `large tips are averaged down to the size limit`() {
        val tip = BrushTipStore.fit(1, 512, 256, ByteArray(512 * 256) { 200.toByte() }, 256)
        assertEquals(256, tip.width)
        assertEquals(128, tip.height)
        assertEquals(200, tip.alpha[0].toInt() and 0xFF)
        assertEquals(200, tip.alpha.last().toInt() and 0xFF)
    }

    @Test
    fun `small tips are kept as they are`() {
        val tip = BrushTipStore.fit(1, 8, 4, ByteArray(32) { it.toByte() }, 256)
        assertEquals(8, tip.width)
        assertEquals(4, tip.height)
        assertEquals(31, tip.alpha[31].toInt())
    }

    @Test
    fun `store assigns increasing ids and forgets deleted tips`() {
        val store = BrushTipStore(File(tmp.root, "brush-tips"))
        assertEquals(0, store.save(2, 2, ByteArray(4) { 9 }))
        assertEquals(1, store.save(3, 1, ByteArray(3) { 7 }))
        val loaded = store.load(1)
        assertNotNull(loaded)
        assertEquals(3, loaded!!.width)
        assertEquals(7, loaded.alpha[0].toInt())
        store.delete(1)
        assertNull(store.load(1))
        assertNotNull(store.load(0))
    }

    @Test
    fun `a tip whose pixels are missing is not saved`() {
        val store = BrushTipStore(File(tmp.root, "brush-tips"))
        assertNull(store.save(4, 4, ByteArray(3)))
    }
}
