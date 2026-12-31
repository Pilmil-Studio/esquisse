package fr.pilmil.esquisse.export

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class StoragePreflightTest {

    @get:Rule
    val tmp = TemporaryFolder()

    @Test
    fun `evaluate detects insufficient, unavailable and ok storage`() {
        val full = StoragePreflight.evaluate(
            availableBytes = 10L * 1024 * 1024,
            requiredBytes = 8L * 1024 * 1024,
            safetyMarginBytes = 4L * 1024 * 1024,
        )
        assertEquals(StorageCheckStatus.INSUFFICIENT, full.status)

        val unavailable = StoragePreflight.evaluate(availableBytes = null, requiredBytes = 1024L)
        assertEquals(StorageCheckStatus.UNAVAILABLE, unavailable.status)
        assertNull(unavailable.availableBytes)

        val neg = StoragePreflight.evaluate(availableBytes = -1L, requiredBytes = 1024L)
        assertEquals(StorageCheckStatus.UNAVAILABLE, neg.status)

        val ok = StoragePreflight.evaluate(
            availableBytes = 100L * 1024 * 1024,
            requiredBytes = 20L * 1024 * 1024,
            safetyMarginBytes = 16L * 1024 * 1024,
        )
        assertEquals(StorageCheckStatus.OK, ok.status)
    }

    @Test
    fun `cleanTempFiles removes only matching temp prefixes`() {
        val dir = tmp.newFolder("cache")
        val t1 = File(dir, "batch_123.png").apply { writeText("x") }
        val t2 = File(dir, "export_456.pdf").apply { writeText("y") }
        val keep = File(dir, "keep_me.dat").apply { writeText("z") }

        val deleted = StoragePreflight.cleanTempFiles(dir)
        assertEquals(2, deleted)
        assertEquals(false, t1.exists())
        assertEquals(false, t2.exists())
        assertEquals(true, keep.exists())
    }
}
