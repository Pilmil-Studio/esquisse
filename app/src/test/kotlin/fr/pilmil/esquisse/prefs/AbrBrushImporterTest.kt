package fr.pilmil.esquisse.prefs

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.DataOutputStream
import kotlin.random.Random

class AbrBrushImporterTest {

    @Test
    fun v1RawBrushKeepsPixelsAndSpacing() {
        val pixels = gradient(8, 4)
        val file = classic(1, listOf(sampled(1, 8, 4, pixels, spacing = 25)))

        val result = AbrBrushImporter.parse(file, "Encres.abr")

        assertNull(result.error)
        val tip = result.tips.single()
        assertEquals("Encres", tip.mask.name)
        assertEquals(8, tip.mask.width)
        assertEquals(4, tip.mask.height)
        assertEquals(25, tip.spacingPercent)
        assertArrayEquals(pixels, tip.mask.alpha)
    }

    @Test
    fun v2PackBitsBrushKeepsNameAndPixels() {
        // Des plages répétées et des littéraux, pour les deux formes de PackBits.
        val pixels = ByteArray(64 * 6) { i -> if (i % 64 < 40) 200.toByte() else (i % 7).toByte() }
        val file = classic(2, listOf(sampled(2, 64, 6, pixels, name = "Craie sèche", rle = true)))

        val tip = AbrBrushImporter.parse(file, "pack.abr").tips.single()

        assertEquals("Craie sèche", tip.mask.name)
        assertArrayEquals(pixels, tip.mask.alpha)
    }

    @Test
    fun computedBrushesAreSkipped() {
        val computed = record(1, ByteArray(14))
        val file = classic(1, listOf(computed, sampled(1, 4, 4, gradient(4, 4))))

        val result = AbrBrushImporter.parse(file, "mix.abr")

        assertEquals(1, result.tips.size)
        assertEquals(1, result.skippedCount)
    }

    @Test
    fun v6RawAndPackBitsSamplesAreRead() {
        for (subversion in listOf(1, 2)) {
            val first = gradient(10, 6)
            val second = ByteArray(12 * 3) { 90 }
            val file = modern(
                subversion,
                listOf(
                    sample(subversion, UUID_A, 10, 6, first),
                    sample(subversion, UUID_B, 12, 3, second, rle = true),
                ),
            )

            val result = AbrBrushImporter.parse(file, "Lot.abr")

            assertEquals(listOf("Lot 1", "Lot 2"), result.tips.map { it.mask.name })
            assertArrayEquals(first, result.tips[0].mask.alpha)
            assertArrayEquals(second, result.tips[1].mask.alpha)
        }
    }

    @Test
    fun sixteenBitSamplesKeepTheHighByte() {
        val wide = bytes { out -> listOf(0x0000, 0x40FF, 0x8001, 0xFFFF).forEach { out.writeShort(it) } }
        val expected = byteArrayOf(0x00, 0x40, 0x80.toByte(), 0xFF.toByte())
        for (rle in listOf(false, true)) {
            val file = modern(2, listOf(sample(2, UUID_A, 4, 1, wide, depth = 16, rle = rle)))

            val tip = AbrBrushImporter.parse(file, "a.abr").tips.single()

            assertArrayEquals(expected, tip.mask.alpha)
        }
    }

    @Test
    fun descriptorSectionProvidesNamesAndSpacing() {
        val file = modern(
            2,
            listOf(sample(2, UUID_A, 4, 4, gradient(4, 4))),
            descriptor = descriptorSection("\$\$\$/Brushes/Id=Pinceau sec", UUID_A, 33.0),
        )

        val tip = AbrBrushImporter.parse(file, "a.abr").tips.single()

        assertEquals("Pinceau sec", tip.mask.name)
        assertEquals(33, tip.spacingPercent)
    }

    @Test
    fun brokenDescriptorDoesNotBlockTips() {
        val file = modern(2, listOf(sample(2, UUID_A, 4, 4, gradient(4, 4))), descriptor = ByteArray(40) { 0x7F })

        assertEquals(1, AbrBrushImporter.parse(file, "a.abr").tips.size)
    }

    @Test
    fun largeTipIsDownsampledKeepingItsRatio() {
        val pixels = ByteArray(1024 * 256) { 128.toByte() }
        val file = modern(2, listOf(sample(2, UUID_A, 1024, 256, pixels, rle = true)))

        val tip = AbrBrushImporter.parse(file, "a.abr").tips.single()

        assertEquals(512, tip.mask.width)
        assertEquals(128, tip.mask.height)
        assertEquals(1024, tip.sourceWidth)
        assertEquals(256, tip.sourceHeight)
        assertTrue(tip.mask.alpha.all { it == 128.toByte() })
    }

    @Test
    fun oversizedDimensionsAreRejected() {
        val huge = record(2, classicBody(1, 100_000, 100_000, ByteArray(0)))

        val result = AbrBrushImporter.parse(classic(1, listOf(huge)), "a.abr")

        assertTrue(result.tips.isEmpty())
        assertEquals(1, result.skippedCount)
        assertEquals(AbrError.CORRUPT, result.error)
    }

    @Test
    fun tipCountIsCapped() {
        val one = sampled(1, 2, 2, gradient(2, 2))
        val file = classic(1, List(AbrBrushImporter.MAX_TIPS + 3) { one })

        val result = AbrBrushImporter.parse(file, "a.abr")

        assertEquals(AbrBrushImporter.MAX_TIPS, result.tips.size)
        assertTrue(result.limitReached)
    }

    @Test
    fun importBrushesGivesDistinctIdsAndBoundedNames() {
        val name = "Un nom de brosse beaucoup trop long pour la liste"
        val one = sampled(2, 4, 4, gradient(4, 4), name = name)

        val brushes = AbrBrushImporter.importBrushes(classic(2, listOf(one, one, one)), "a.abr")

        assertEquals(3, brushes.map { it.id }.toSet().size)
        assertEquals(3, brushes.map { it.name }.toSet().size)
        assertTrue(brushes.all { it.name.length <= CustomBrushStore.MAX_NAME_LENGTH })
    }

    @Test
    fun truncatedFileKeepsTheCompleteTips() {
        val one = sampled(1, 8, 8, gradient(8, 8))
        val file = classic(1, listOf(one, one))

        val result = AbrBrushImporter.parse(file.copyOf(file.size - 5), "a.abr")

        assertEquals(1, result.tips.size)
        assertTrue(result.damaged)
        assertNull(result.error)
    }

    @Test
    fun everyTruncationIsHandled() {
        val files = listOf(
            classic(2, listOf(sampled(2, 16, 4, gradient(16, 4), name = "x", rle = true))),
            modern(
                2,
                listOf(sample(2, UUID_A, 16, 4, gradient(16, 4), rle = true)),
                descriptor = descriptorSection("n", UUID_A, 10.0),
            ),
        )
        for (file in files) {
            for (length in 0 until file.size) {
                assertNotNull(AbrBrushImporter.parse(file.copyOf(length), "a.abr"))
            }
        }
    }

    @Test
    fun randomCorruptionNeverThrows() {
        val file = modern(
            2,
            listOf(sample(2, UUID_A, 16, 8, gradient(16, 8), rle = true)),
            descriptor = descriptorSection("n", UUID_A, 10.0),
        )
        val random = Random(52)
        repeat(2_000) {
            val copy = file.copyOf()
            repeat(4) { copy[random.nextInt(4, copy.size)] = random.nextInt().toByte() }
            assertNotNull(AbrBrushImporter.parse(copy, "a.abr"))
        }
    }

    @Test
    fun foreignAndOversizedInputsAreRefused() {
        assertEquals(AbrError.UNSUPPORTED_VERSION, AbrBrushImporter.parse(byteArrayOf(1, 2), "a").error)
        assertEquals(AbrError.UNSUPPORTED_VERSION, AbrBrushImporter.parse("{\"version\":1}".toByteArray(), "a").error)
        val tooLarge = ByteArray(AbrBrushImporter.MAX_INPUT_BYTES + 1)
        assertEquals(AbrError.TOO_LARGE, AbrBrushImporter.parse(tooLarge, "a").error)
        assertNull(AbrBrushImporter.readBounded(ByteArrayInputStream(tooLarge)))
        assertEquals(3, AbrBrushImporter.readBounded(ByteArrayInputStream(byteArrayOf(1, 2, 3)))?.size)
    }

    @Test
    fun packWithoutSampledBrushIsReported() {
        val result = AbrBrushImporter.parse(classic(1, listOf(record(1, ByteArray(14)))), "a.abr")

        assertEquals(AbrError.NO_SAMPLED_BRUSH, result.error)
    }

    private fun gradient(width: Int, height: Int) = ByteArray(width * height) { (it * 7).toByte() }

    private fun bytes(write: (DataOutputStream) -> Unit): ByteArray {
        val out = ByteArrayOutputStream()
        DataOutputStream(out).use(write)
        return out.toByteArray()
    }

    private fun record(type: Int, body: ByteArray) = bytes {
        it.writeShort(type)
        it.writeInt(body.size)
        it.write(body)
    }

    private fun classic(version: Int, records: List<ByteArray>) = bytes { out ->
        out.writeShort(version)
        out.writeShort(records.size)
        records.forEach { out.write(it) }
    }

    private fun classicBody(
        version: Int,
        width: Int,
        height: Int,
        data: ByteArray,
        name: String = "",
        spacing: Int = 10,
        rle: Boolean = false,
    ) = bytes { out ->
        out.writeInt(0)
        out.writeShort(spacing)
        if (version == 2) writeUnicode(out, name)
        out.writeByte(1)
        repeat(4) { out.writeShort(0) }
        writeBitmapHeader(out, width, height, 8, rle)
        out.write(data)
    }

    private fun sampled(
        version: Int,
        width: Int,
        height: Int,
        pixels: ByteArray,
        name: String = "",
        spacing: Int = 10,
        rle: Boolean = false,
    ): ByteArray {
        val data = if (rle) packRows(pixels, width, height) else pixels
        return record(2, classicBody(version, width, height, data, name, spacing, rle))
    }

    private fun sample(
        subversion: Int,
        uuid: String,
        width: Int,
        height: Int,
        pixels: ByteArray,
        depth: Int = 8,
        rle: Boolean = false,
    ) = bytes { out ->
        out.writeByte(uuid.length)
        out.writeBytes(uuid)
        out.write(ByteArray(if (subversion == 1) 10 else 264))
        writeBitmapHeader(out, width, height, depth, rle)
        out.write(if (rle) packRows(pixels, width * depth / 8, height) else pixels)
    }

    private fun writeBitmapHeader(out: DataOutputStream, width: Int, height: Int, depth: Int, rle: Boolean) {
        out.writeInt(0)
        out.writeInt(0)
        out.writeInt(height)
        out.writeInt(width)
        out.writeShort(depth)
        out.writeByte(if (rle) 1 else 0)
    }

    private fun modern(subversion: Int, samples: List<ByteArray>, descriptor: ByteArray? = null) = bytes { out ->
        out.writeShort(6)
        out.writeShort(subversion)
        val samp = bytes { section ->
            samples.forEach {
                section.writeInt(it.size)
                section.write(it)
                section.write(ByteArray((4 - it.size % 4) % 4))
            }
        }
        writeSection(out, "samp", samp)
        descriptor?.let { writeSection(out, "desc", it) }
    }

    private fun writeSection(out: DataOutputStream, key: String, data: ByteArray) {
        out.writeBytes("8BIM")
        out.writeBytes(key)
        out.writeInt(data.size)
        out.write(data)
    }

    /** Descripteur réduit : `Brsh` (liste) > préréglage (`Nm  `, `Brsh` > `Spcn`, `sampledData`). */
    private fun descriptorSection(name: String, uuid: String, spacing: Double) = bytes { out ->
        out.writeInt(16)
        writeObjectHeader(out, 1)
        writeKey(out, "Brsh", "VlLs")
        out.writeInt(1)
        out.writeBytes("Objc")
        writeObjectHeader(out, 2)
        writeKey(out, "Nm  ", "TEXT")
        writeUnicode(out, name)
        writeKey(out, "Brsh", "Objc")
        writeObjectHeader(out, 2)
        writeKey(out, "Spcn", "UntF")
        out.writeBytes("#Prc")
        out.writeDouble(spacing)
        writeKey(out, "sampledData", "TEXT")
        writeUnicode(out, uuid)
    }

    private fun writeObjectHeader(out: DataOutputStream, itemCount: Int) {
        writeUnicode(out, "")
        out.writeInt(0)
        out.writeBytes("null")
        out.writeInt(itemCount)
    }

    private fun writeKey(out: DataOutputStream, key: String, type: String) {
        out.writeInt(if (key.length == 4) 0 else key.length)
        out.writeBytes(key)
        out.writeBytes(type)
    }

    private fun writeUnicode(out: DataOutputStream, text: String) {
        out.writeInt(text.length + 1)
        out.writeChars(text)
        out.writeShort(0)
    }

    /** PackBits ligne à ligne, précédé de la table des longueurs compressées. */
    private fun packRows(pixels: ByteArray, rowBytes: Int, height: Int): ByteArray {
        val rows = List(height) { packRow(pixels.copyOfRange(it * rowBytes, (it + 1) * rowBytes)) }
        return bytes { out ->
            rows.forEach { out.writeShort(it.size) }
            rows.forEach { out.write(it) }
        }
    }

    private fun packRow(row: ByteArray): ByteArray {
        val out = ByteArrayOutputStream()
        var i = 0
        while (i < row.size) {
            var run = 1
            while (i + run < row.size && run < 128 && row[i + run] == row[i]) run++
            if (run >= 2) {
                out.write(257 - run)
                out.write(row[i].toInt())
            } else {
                while (i + run < row.size && run < 128 && row[i + run] != row[i + run - 1]) run++
                out.write(run - 1)
                out.write(row, i, run)
            }
            i += run
        }
        return out.toByteArray()
    }

    private companion object {
        const val UUID_A = "11111111-2222-3333-4444-555555555555"
        const val UUID_B = "66666666-7777-8888-9999-000000000000"
    }
}
