package fr.pilmil.esquisse.provenance

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

class ProofArchiveBuilderTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun roundTripsCompleteEsqProofBundle() {
        val signer = SoftwareEcdsaP256Signer.generate()
        val manifestBytes = """{"schema":"fr.pilmil.esquisse.proof.v1"}""".toByteArray(Charsets.UTF_8)
        val env = AndroidKeystoreSigner.buildEnvelope(signer, manifestBytes)

        val journalFile = File(tempFolder.root, "journal.bin").apply { writeBytes(byteArrayOf(1, 2, 3, 4)) }
        val assetFile = File(tempFolder.root, "tip.bin").apply { writeBytes(byteArrayOf(9, 8, 7)) }
        val fontFile = File(tempFolder.root, "sample.ttf").apply { writeBytes(byteArrayOf(5, 6, 7)) }
        val importFile = File(tempFolder.root, "bg.png").apply { writeBytes(byteArrayOf(8, 9)) }
        val receipt = byteArrayOf(0x30, 0x05, 0x02, 0x01, 0x00)
        val outFile = File(tempFolder.root, "oeuvre.esqproof")

        ProofArchiveBuilder.writeBundle(
            outFile = outFile,
            envelope = env,
            manifestBytes = manifestBytes,
            journalFile = journalFile,
            assetFiles = mapOf(
                "abc.bin" to assetFile,
                "fonts/sample.ttf" to fontFile,
                "imports/bg.png" to importFile,
            ),
            receiptFiles = mapOf("ancrage.tsr" to receipt),
        )

        val parsed = ProofArchiveBuilder.readBundle(outFile.readBytes()).getOrThrow()
        assertEquals(env, ProvenanceEnvelope.parseOrNull(parsed.envelopeJson))
        assertArrayEquals(manifestBytes, parsed.manifestBytes)
        assertArrayEquals(byteArrayOf(1, 2, 3, 4), parsed.journalBytes)
        assertArrayEquals(byteArrayOf(9, 8, 7), parsed.assets["abc.bin"])
        assertArrayEquals(byteArrayOf(5, 6, 7), parsed.assets["fonts/sample.ttf"])
        assertArrayEquals(byteArrayOf(8, 9), parsed.assets["imports/bg.png"])
        assertArrayEquals(receipt, parsed.timestamps["ancrage.tsr"])
    }

    @Test
    fun rejectsTraversalDuplicatesAndMissingEnvelope() {
        val traversalZip = rawZip(
            "proof_envelope.json" to "{}".toByteArray(),
            "../evil.txt" to "boom".toByteArray(),
        )
        assertTrue(ProofArchiveBuilder.readBundle(traversalZip).isFailure)

        val dupZip = rawDuplicateZip("proof_envelope.json", "{}".toByteArray())
        assertTrue(ProofArchiveBuilder.readBundle(dupZip).isFailure)

        val missingEnvZip = rawZip("manifest.json" to "{}".toByteArray())
        assertTrue(ProofArchiveBuilder.readBundle(missingEnvZip).isFailure)
    }

    private fun rawDuplicateZip(name: String, data: ByteArray): ByteArray {
        val nameBytes = name.toByteArray(Charsets.UTF_8)
        val crc = java.util.zip.CRC32().apply { update(data) }.value.toInt()
        val out = ByteArrayOutputStream()
        fun le16(v: Int) { out.write(v and 0xff); out.write((v ushr 8) and 0xff) }
        fun le32(v: Int) {
            out.write(v and 0xff); out.write((v ushr 8) and 0xff)
            out.write((v ushr 16) and 0xff); out.write((v ushr 24) and 0xff)
        }
        val offsets = IntArray(2)
        repeat(2) { i ->
            offsets[i] = out.size()
            le32(0x04034b50); le16(20); le16(0); le16(0); le16(0); le16(0)
            le32(crc); le32(data.size); le32(data.size); le16(nameBytes.size); le16(0)
            out.write(nameBytes); out.write(data)
        }
        val cdStart = out.size()
        repeat(2) { i ->
            le32(0x02014b50); le16(20); le16(20); le16(0); le16(0); le16(0); le16(0)
            le32(crc); le32(data.size); le32(data.size); le16(nameBytes.size); le16(0); le16(0)
            le16(0); le16(0); le32(0); le32(offsets[i]); out.write(nameBytes)
        }
        val cdSize = out.size() - cdStart
        le32(0x06054b50); le16(0); le16(0); le16(2); le16(2); le32(cdSize); le32(cdStart); le16(0)
        return out.toByteArray()
    }

    private fun rawZip(vararg entries: Pair<String, ByteArray>): ByteArray {
        val out = ByteArrayOutputStream()
        ZipOutputStream(out).use { zip ->
            for ((name, data) in entries) {
                zip.putNextEntry(ZipEntry(name))
                zip.write(data)
                zip.closeEntry()
            }
        }
        return out.toByteArray()
    }
}
