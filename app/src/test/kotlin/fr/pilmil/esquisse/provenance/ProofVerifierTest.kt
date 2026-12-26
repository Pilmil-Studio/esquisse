package fr.pilmil.esquisse.provenance

import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.NativeReceiptInspection
import fr.pilmil.esquisse.engine.NativeReplayResult
import fr.pilmil.esquisse.library.SimpleJson
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.ByteBuffer
import java.security.MessageDigest
import java.util.zip.CRC32
import java.util.zip.Deflater
import java.util.zip.InflaterInputStream
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream
import java.util.zip.ZipOutputStream

class ProofVerifierTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    private fun assetsBip39Dir(): File {
        val candidates = listOf(
            File("src/main/assets/bip39"),
            File("app/src/main/assets/bip39"),
        )
        return candidates.firstOrNull { it.isDirectory }
            ?: error("Dossier assets/bip39 introuvable")
    }

    /**
     * Adaptateur pur JVM reproduisant l'inspection PNG (`esQp`, `artifact_sha256`, `canonical_pixels_sha256`,
     * `pHash`/`dHash`), ORA (`META-INF/esquisse-proof.json`, `ora_entries_sha256`), `.tsr`/`.ots` et
     * le contrôle de rejeu Niveau 2 sans dépendance `libesquisse.so`.
     */
    private inner class JvmTestProvenanceAdapter(
        private val decodedImages: Map<String, DecodedImagePixels> = emptyMap(),
        private val replayHandler: (ReplayVerifyRequest) -> NativeReplayResult = { req ->
            NativeReplayResult(
                rc = EsquisseConstants.ES_OK,
                verdict = EsquisseEngine.REPLAY_VERIFIED_FULL,
                canvasWidth = req.canvasW.coerceAtLeast(32),
                canvasHeight = req.canvasH.coerceAtLeast(32),
                replayedLastSeq = req.expectedLastSeq ?: 1L,
                replayedRecordCount = req.expectedLastSeq ?: 1L,
                replayedStrokeCount = req.expectedStrokeCount ?: 0L,
                replayedTotalSampleCount = req.expectedTotalSampleCount ?: 0L,
                replayedChainHeadSha256 = req.expectedChainHeadSha256 ?: ByteArray(32),
                replayedPixelsSha256 = req.expectedPixelsSha256 ?: ByteArray(32),
                replayedPhash64 = req.expectedPhash64?.toLong() ?: 0L,
                replayedDhash64 = req.expectedDhash64?.toLong() ?: 0L,
                phashDistance = 0,
                dhashDistance = 0,
                maxChannelDiff = 0,
            )
        },
    ) : ProvenanceNativeAdapter {

        override fun inspectPng(path: String): PngArtifactInspection? {
            val bytes = File(path).readBytes()
            return parsePng(bytes)
        }

        override fun inspectOra(path: String): OraArtifactInspection? {
            val bytes = File(path).readBytes()
            return parseOra(bytes)
        }

        override fun inspectReceipt(bytes: ByteArray, expectedDigest32: ByteArray): NativeReceiptInspection {
            if (bytes.size >= 40 && bytes.copyOfRange(0, OTS_MAGIC.size).contentEquals(OTS_MAGIC)) {
                val digestOffset = OTS_MAGIC.size + 2 // version (0x01) + sha256 op (0x08)
                val matches = bytes.size >= digestOffset + 32 &&
                    bytes[OTS_MAGIC.size] == 0x01.toByte() &&
                    bytes[OTS_MAGIC.size + 1] == 0x08.toByte() &&
                    bytes.copyOfRange(digestOffset, digestOffset + 32).contentEquals(expectedDigest32)
                return NativeReceiptInspection(
                    rc = if (matches) EsquisseConstants.ES_OK else EsquisseConstants.ES_ERR_CORRUPTED,
                    kind = EsquisseEngine.RECEIPT_OPENTIMESTAMPS,
                    status = if (matches) EsquisseEngine.RECEIPT_STATUS_VALID else EsquisseEngine.RECEIPT_STATUS_DIGEST_MISMATCH,
                    hasGenTime = false,
                    genTimeEpochS = 0L,
                    genTimeUtc = "",
                )
            }
            if (bytes.size >= 38 && bytes[0] == 0x30.toByte()) {
                val idx = indexOfSubarray(bytes, expectedDigest32)
                return NativeReceiptInspection(
                    rc = if (idx >= 0) EsquisseConstants.ES_OK else EsquisseConstants.ES_ERR_CORRUPTED,
                    kind = EsquisseEngine.RECEIPT_RFC3161,
                    status = if (idx >= 0) EsquisseEngine.RECEIPT_STATUS_VALID else EsquisseEngine.RECEIPT_STATUS_DIGEST_MISMATCH,
                    hasGenTime = idx >= 0,
                    genTimeEpochS = if (idx >= 0) 1766692800L else 0L,
                    genTimeUtc = if (idx >= 0) "2025-12-25T20:00:00Z" else "",
                )
            }
            return NativeReceiptInspection(
                rc = EsquisseConstants.ES_ERR_CORRUPTED,
                kind = EsquisseEngine.RECEIPT_UNKNOWN,
                status = EsquisseEngine.RECEIPT_STATUS_UNKNOWN_FORMAT,
                hasGenTime = false,
                genTimeEpochS = 0L,
                genTimeUtc = "",
            )
        }

        override fun replayVerify(request: ReplayVerifyRequest): NativeReplayResult =
            replayHandler(request)

        override fun decodeImagePixels(file: File): DecodedImagePixels? =
            decodedImages[file.absolutePath]
    }

    @Test
    fun verifiesSignedPngWithTwoLevelAtelierIdentityAndQrArtistTrust() {
        val wordLists = AtelierMasterKey.loadAllWordLists(assetsBip39Dir())
        val identityFile = File(tempFolder.root, "provenance/artist_identity.json")
        val masterKey = AtelierMasterKey(identityFile, wordLists, clockUtc = { "2026-12-25T20:00:00Z" })
        val deviceSigner = SoftwareEcdsaP256Signer.generate()
        val created = masterKey.createNewIdentity("Élodie V.", Bip39Language.FR, deviceSigner)

        val w = 32
        val h = 32
        val pixels = ByteArray(w * h * 4) { i -> ((i * 17 + 23) and 0xff).toByte() }
        val canonicalPxSha = EcDsaEncoding.hexEncode(ProofExporter.computeCanonicalPixelsSha256(pixels, w, h, 4))
        val (phash, dhash) = PerceptualHashKotlin.compute(pixels, w, h, 4)!!
        val barePng = buildMinimalPng(w, h, pixels, esQpJson = null)
        val bareArtSha = EcDsaEncoding.hexEncode(sha256(barePng))

        val manifestBytes = buildManifestBytes(
            width = w,
            height = h,
            withPaper = false,
            canonicalPixelsSha = canonicalPxSha,
            phash64 = phash,
            dhash64 = dhash,
            artifactFormat = "png",
            artifactSha = bareArtSha,
        )
        val exporter = ProofExporter(deviceSigner, masterKey)
        val envelope = exporter.buildSignedEnvelope(manifestBytes)
        val signedPng = buildMinimalPng(w, h, pixels, esQpJson = envelope.toJson(pretty = false))
        val pngFile = File(tempFolder.root, "oeuvre.png").apply { writeBytes(signedPng) }

        val verifier = ProofVerifier(native = JvmTestProvenanceAdapter(), tempRootDir = tempFolder.root)

        // Sans référence de confiance -> VERIFIED_UNTRUSTED_KEY
        val untrusted = verifier.verify(pngFile)
        assertEquals(ProvenanceVerdict.VERIFIED_UNTRUSTED_KEY, untrusted.verdict)
        assertEquals(created.identity.masterShortId, untrusted.masterShortId)
        assertEquals(deviceSigner.shortKeyId(), untrusted.deviceShortId)

        // Avec QR public ESQKEY1|... -> VERIFIED_EXACT et nom d'artiste extrait
        val qrPayload = masterKey.buildQrPayload()!!
        val trustedByQr = verifier.verify(pngFile, expectedKeyReference = qrPayload)
        assertEquals(ProvenanceVerdict.VERIFIED_EXACT, trustedByQr.verdict)
        assertEquals("Élodie V.", trustedByQr.artistName)
        assertEquals(KeyTrustStatus.TRUSTED_EXACT, trustedByQr.trustStatus)

        // Copie PNG dont les pixels ont été altérés en conservant esQp -> TAMPERED_CONTENT
        val alteredPixels = pixels.copyOf().apply { this[0] = (this[0].toInt() xor 0x7f).toByte() }
        val tamperedPng = buildMinimalPng(w, h, alteredPixels, esQpJson = envelope.toJson(pretty = false))
        val tamperedFile = File(tempFolder.root, "tampered.png").apply { writeBytes(tamperedPng) }
        val tamperedReport = verifier.verify(tamperedFile, expectedKeyReference = qrPayload)
        assertEquals(ProvenanceVerdict.TAMPERED_CONTENT, tamperedReport.verdict)

        // PDF valide + preuve séparée liée par artifact_sha256 -> VERIFIED_EXACT ; PDF altéré -> TAMPERED_CONTENT
        val pdfBytes = "%PDF-1.4\n1 0 obj << >> endobj\n%%EOF\n".toByteArray(Charsets.UTF_8)
        val pdfFile = File(tempFolder.root, "planche.pdf").apply { writeBytes(pdfBytes) }
        val pdfManifest = buildManifestBytes(
            width = w,
            height = h,
            withPaper = true,
            canonicalPixelsSha = canonicalPxSha,
            phash64 = phash,
            dhash64 = dhash,
            artifactFormat = "pdf",
            artifactSha = EcDsaEncoding.hexEncode(sha256(pdfBytes)),
        )
        val pdfEnv = exporter.buildSignedEnvelope(pdfManifest)
        val pdfProofFile = File(tempFolder.root, "planche.esqproof.json").apply {
            writeText(pdfEnv.toJson(pretty = false), Charsets.UTF_8)
        }
        assertEquals(
            ProvenanceVerdict.VERIFIED_EXACT,
            verifier.verify(pdfFile, companionProofFile = pdfProofFile, expectedKeyReference = qrPayload).verdict,
        )
        val badPdfFile = File(tempFolder.root, "planche_tampered.pdf").apply {
            writeBytes(pdfBytes + byteArrayOf(0x20))
        }
        assertEquals(
            ProvenanceVerdict.TAMPERED_CONTENT,
            verifier.verify(badPdfFile, companionProofFile = pdfProofFile, expectedKeyReference = qrPayload).verdict,
        )
    }

    @Test
    fun verifiesSignedOraAndPerceptualCopyAndRevokedDevice() {
        val wordLists = AtelierMasterKey.loadAllWordLists(assetsBip39Dir())
        val identityFile = File(tempFolder.root, "provenance/artist_identity.json")
        val masterKey = AtelierMasterKey(identityFile, wordLists, clockUtc = { "2026-12-25T20:00:00Z" })
        val deviceSigner = SoftwareEcdsaP256Signer.generate()
        val created = masterKey.createNewIdentity("Léo", Bip39Language.FR, deviceSigner)

        val w = 32
        val h = 32
        val pixels = ByteArray(w * h * 4)
        for (y in 0 until h) {
            for (x in 0 until w) {
                val off = (y * w + x) * 4
                val inCircle = (x - 10) * (x - 10) + (y - 11) * (y - 11) <= 36
                val inDiag = kotlin.math.abs(x - y) <= 2 && x >= 14
                when {
                    inCircle -> {
                        pixels[off + 0] = 0x1E.toByte()
                        pixels[off + 1] = 0x6B.toByte()
                        pixels[off + 2] = 0x7B.toByte()
                    }
                    inDiag -> {
                        pixels[off + 0] = 0xB8.toByte()
                        pixels[off + 1] = 0x5D.toByte()
                        pixels[off + 2] = 0x38.toByte()
                    }
                    else -> {
                        pixels[off + 0] = 0xF7.toByte()
                        pixels[off + 1] = 0xF4.toByte()
                        pixels[off + 2] = 0xEE.toByte()
                    }
                }
                pixels[off + 3] = 0xff.toByte()
            }
        }
        val canonicalPxSha = EcDsaEncoding.hexEncode(ProofExporter.computeCanonicalPixelsSha256(pixels, w, h, 4))
        val (phash, dhash) = PerceptualHashKotlin.compute(pixels, w, h, 4)!!
        val mergedPng = buildMinimalPng(w, h, pixels, esQpJson = null)
        val stackXml = "<image w=\"$w\" h=\"$h\"/>".toByteArray(Charsets.UTF_8)
        val oraEntriesSha = computeOraEntriesSha256(
            mapOf(
                "mimetype" to "image/openraster".toByteArray(Charsets.UTF_8),
                "mergedimage.png" to mergedPng,
                "stack.xml" to stackXml,
            ),
        )
        val manifestBytes = buildManifestBytes(
            width = w,
            height = h,
            withPaper = true,
            canonicalPixelsSha = canonicalPxSha,
            phash64 = phash,
            dhash64 = dhash,
            artifactFormat = "ora",
            artifactSha = "0".repeat(64),
            oraEntriesSha = oraEntriesSha,
        )
        val exporter = ProofExporter(deviceSigner, masterKey)
        val envelope = exporter.buildSignedEnvelope(manifestBytes)
        val oraBytes = buildOraZip(
            mergedPng = mergedPng,
            stackXml = stackXml,
            proofJson = envelope.toJson(pretty = false).toByteArray(Charsets.UTF_8),
        )
        val oraFile = File(tempFolder.root, "dessin.ora").apply { writeBytes(oraBytes) }

        val qr = masterKey.buildQrPayload()!!
        val verifierNoCopy = ProofVerifier(native = JvmTestProvenanceAdapter(), tempRootDir = tempFolder.root)
        val oraReport = verifierNoCopy.verify(oraFile, expectedKeyReference = qr)
        assertEquals(ProvenanceVerdict.VERIFIED_EXACT, oraReport.verdict)
        assertEquals("Léo", oraReport.artistName)

        // Copie recompressée (légère perturbation JPEG) avec .esqproof.json compagnon -> VERIFIED_PERCEPTUAL_COPY
        val recompressedPixels = pixels.copyOf().apply {
            for (i in indices step 4) {
                this[i] = ((this[i].toInt() and 0xff) xor 1).toByte()
            }
        }
        val jpgCopyFile = File(tempFolder.root, "social_copy.jpg").apply { writeBytes(byteArrayOf(0xFF.toByte(), 0xD8.toByte(), 0xFF.toByte())) }
        val proofJsonFile = File(tempFolder.root, "oeuvre.esqproof.json")
        exporter.exportLightweightProofJson(proofJsonFile, envelope)

        val copyAdapter = JvmTestProvenanceAdapter(
            decodedImages = mapOf(
                jpgCopyFile.absolutePath to DecodedImagePixels(w, h, 4, recompressedPixels),
            ),
        )
        val copyVerifier = ProofVerifier(native = copyAdapter, tempRootDir = tempFolder.root)
        val copyReport = copyVerifier.verify(
            artifactFile = jpgCopyFile,
            companionProofFile = proofJsonFile,
            expectedKeyReference = qr,
        )
        assertEquals(ProvenanceVerdict.VERIFIED_PERCEPTUAL_COPY, copyReport.verdict)
        assertTrue((copyReport.phashDistance ?: 99) <= PerceptualHashKotlin.DEFAULT_PHASH_MAX_DIST)

        // Révocation post-perte via revoked_devices -> KEY_REVOKED
        val decoded = AtelierMasterKey.detectAndDecode12(created.mnemonicWords.joinToString(" "), wordLists)
            as Bip39DecodeResult.Valid
        masterKey.revokeLostDevice(decoded.entropy, deviceSigner.keyFingerprintSha256Hex(), "Tablette volée")
        val revokedKeyCardJson = masterKey.buildPublicKeyCardJson()!!
        val revokedReport = verifierNoCopy.verify(
            artifactFile = oraFile,
            extraKeyCardsJson = listOf(revokedKeyCardJson),
        )
        assertEquals(ProvenanceVerdict.KEY_REVOKED, revokedReport.verdict)
    }

    @Test
    fun verifiesReceiptsAndLevel2ReplayBundleAndExporterSafGuards() {
        val deviceSigner = SoftwareEcdsaP256Signer.generate()
        val w = 32
        val h = 32
        val pixels = ByteArray(w * h * 4) { 0x55.toByte() }
        val canonicalPxSha = EcDsaEncoding.hexEncode(ProofExporter.computeCanonicalPixelsSha256(pixels, w, h, 4))
        val (phash, dhash) = PerceptualHashKotlin.compute(pixels, w, h, 4)!!
        val manifestBytes = buildManifestBytes(
            width = w,
            height = h,
            withPaper = true,
            canonicalPixelsSha = canonicalPxSha,
            phash64 = phash,
            dhash64 = dhash,
            artifactFormat = "png",
            artifactSha = "a".repeat(64),
        )
        val adapter = JvmTestProvenanceAdapter()
        val exporter = ProofExporter(
            signer = deviceSigner,
            artistIdentityProvider = { null },
            tsqBuilder = { d, n -> d + n },
            receiptInspector = { bytes, digest -> adapter.inspectReceipt(bytes, digest) },
        )
        val baseEnv = exporter.buildSignedEnvelope(manifestBytes)
        val digest32 = EcDsaEncoding.hexDecodeOrNull(baseEnv.proofDigestSha256)!!

        // Export .tsq
        val tsqFile = File(tempFolder.root, "req.tsq")
        val tsq = exporter.exportTsq(baseEnv.proofDigestSha256, tsqFile)
        assertEquals(40, tsq.size)

        // Import SAF valide .tsr et .ots dans proof_receipts/
        val feuilletDir = File(tempFolder.root, "feuillet_1").apply { mkdirs() }
        val journalFile = File(feuilletDir, "journal.bin").apply { writeBytes(byteArrayOf(1, 2, 3, 4)) }
        val validTsr = byteArrayOf(0x30, 0x24, 0x04, 0x20) + digest32 + byteArrayOf(0x00, 0x00)
        val validOts = OTS_MAGIC + byteArrayOf(0x01, 0x08) + digest32

        val importedTsr = exporter.importTimestampReceipt(feuilletDir, "ancrage.tsr", validTsr, baseEnv.proofDigestSha256)
        assertTrue(importedTsr.isSuccess)
        assertTrue(File(feuilletDir, "proof_receipts/ancrage.tsr").isFile)

        val importedOts = exporter.importTimestampReceipt(feuilletDir, "bitcoin.ots", validOts, baseEnv.proofDigestSha256)
        assertTrue(importedOts.isSuccess)

        // Rejet reçu mauvaise empreinte & rejet traversée de chemin
        val badOts = OTS_MAGIC + byteArrayOf(0x01, 0x08) + ByteArray(32) { 0x7f }
        assertTrue(exporter.importTimestampReceipt(feuilletDir, "bad.ots", badOts, baseEnv.proofDigestSha256).isFailure)
        assertTrue(exporter.importTimestampReceipt(feuilletDir, "../evil.tsr", validTsr, baseEnv.proofDigestSha256).isFailure)
        assertTrue(exporter.importTimestampReceipt(feuilletDir, "secret.p12", validTsr, baseEnv.proofDigestSha256).isFailure)

        // Export .esqlog et paquet complet .esqproof avec collecte des reçus proof_receipts/
        val rawLogOut = File(tempFolder.root, "export.esqlog")
        exporter.exportRawJournal(feuilletDir, rawLogOut)
        assertEquals(4L, rawLogOut.length())

        val bundleOut = File(tempFolder.root, "complet.esqproof")
        exporter.exportProofBundle(
            outFile = bundleOut,
            input = ProofBundleExportInput(
                manifestBytes = manifestBytes,
                envelope = baseEnv,
                journalFile = journalFile,
                assetFiles = mapOf("tip_1.bin" to File(tempFolder.root, "tip.bin").apply { writeBytes(byteArrayOf(7, 8)) }),
            ),
            feuilletDir = feuilletDir,
        )

        val store = TrustedKeysStore(File(tempFolder.root, "trusted.json")).apply {
            importKeyCardJson(AndroidKeystoreSigner.buildKeyCard(deviceSigner, "Test").toJson()).getOrThrow()
        }
        var seenJournalExists = false
        var seenAssetExists = false
        val replayAdapter = JvmTestProvenanceAdapter { req ->
            seenJournalExists = File(req.journalPath).isFile
            seenAssetExists = req.assetsDir != null && File(req.assetsDir!!, "assets/tip_1.bin").isFile
            NativeReplayResult(
                rc = EsquisseConstants.ES_OK,
                verdict = EsquisseEngine.REPLAY_VERIFIED_FULL,
                canvasWidth = 32,
                canvasHeight = 32,
                replayedLastSeq = 4L,
                replayedRecordCount = 4L,
                replayedStrokeCount = 2L,
                replayedTotalSampleCount = 20L,
                replayedChainHeadSha256 = ByteArray(32),
                replayedPixelsSha256 = ByteArray(32),
                replayedPhash64 = phash.toLong(),
                replayedDhash64 = dhash.toLong(),
                phashDistance = 0,
                dhashDistance = 0,
                maxChannelDiff = 0,
            )
        }
        val verifier = ProofVerifier(native = replayAdapter, tempRootDir = tempFolder.root)
        val report = verifier.verify(bundleOut, trustedKeysStore = store, runLevel2Replay = true)
        assertTrue(seenJournalExists)
        assertTrue(seenAssetExists)
        assertEquals(ProvenanceVerdict.VERIFIED_FULL, report.verdict)
        assertEquals(ProvenanceVerdict.VERIFIED_FULL, report.replayVerdict)
        assertTrue(report.timestampReceipts.size >= 2)
        assertTrue(report.timestampReceipts.all { it.valid })

        // Rejet d'un reçu supplémentaire avec mauvaise empreinte
        val badExtra = verifier.verify(
            bundleOut,
            trustedKeysStore = store,
            extraReceipts = listOf(badOts),
            runLevel2Replay = false,
        )
        assertEquals(ProvenanceVerdict.INVALID_RECEIPT, badExtra.verdict)
        assertFalse(badExtra.timestampReceipts.last().valid)
    }

    private fun buildManifestBytes(
        width: Int,
        height: Int,
        withPaper: Boolean,
        canonicalPixelsSha: String,
        phash64: ULong,
        dhash64: ULong,
        artifactFormat: String,
        artifactSha: String,
        oraEntriesSha: String? = null,
    ): ByteArray {
        val artMap = linkedMapOf<String, Any?>(
            "format" to artifactFormat,
            "artifact_sha256" to artifactSha,
        )
        if (oraEntriesSha != null) {
            artMap["ora_entries_sha256"] = oraEntriesSha
        }
        val root = linkedMapOf<String, Any?>(
            "schema" to "fr.pilmil.esquisse.proof.v1",
            "document_id" to "550e8400-e29b-41d4-a716-446655440000",
            "journal" to linkedMapOf<String, Any?>(
                "chain_head_sha256" to "b".repeat(64),
                "last_seq" to 4,
                "record_count" to 4,
            ),
            "render" to linkedMapOf<String, Any?>(
                "canvas_width" to width,
                "canvas_height" to height,
                "with_paper" to withPaper,
                "paper_tint_argb" to "fff7f4ee",
                "paper_grain_milli" to 30,
                "canonical_pixels_sha256" to canonicalPixelsSha,
                "perceptual_hashes" to linkedMapOf<String, Any?>(
                    "phash_64" to phash64.toString(16).padStart(16, '0'),
                    "dhash_64" to dhash64.toString(16).padStart(16, '0'),
                ),
            ),
            "artifact" to artMap,
            "session_stats" to linkedMapOf<String, Any?>(
                "stroke_count" to 2,
                "total_sample_count" to 20,
            ),
        )
        return SimpleJson.formatCompactObject(root).toByteArray(Charsets.UTF_8)
    }

    private fun buildMinimalPng(width: Int, height: Int, rgba: ByteArray, esQpJson: String?): ByteArray {
        val out = ByteArrayOutputStream()
        out.write(byteArrayOf(0x89.toByte(), 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A))

        val ihdr = ByteBuffer.allocate(13).apply {
            putInt(width)
            putInt(height)
            put(8) // bit depth
            put(6) // color type RGBA
            put(0)
            put(0)
            put(0)
        }.array()
        writePngChunk(out, "IHDR", ihdr)

        val scanlines = ByteArrayOutputStream()
        val stride = width * 4
        for (y in 0 until height) {
            scanlines.write(0) // filter None
            scanlines.write(rgba, y * stride, stride)
        }
        val compressed = deflate(scanlines.toByteArray())
        writePngChunk(out, "IDAT", compressed)

        if (esQpJson != null) {
            writePngChunk(out, "esQp", esQpJson.toByteArray(Charsets.UTF_8))
        }
        writePngChunk(out, "IEND", ByteArray(0))
        return out.toByteArray()
    }

    private fun writePngChunk(out: ByteArrayOutputStream, type: String, data: ByteArray) {
        val lenBytes = ByteBuffer.allocate(4).putInt(data.size).array()
        val typeBytes = type.toByteArray(Charsets.US_ASCII)
        val crc = CRC32().apply {
            update(typeBytes)
            update(data)
        }.value.toInt()
        val crcBytes = ByteBuffer.allocate(4).putInt(crc).array()
        out.write(lenBytes)
        out.write(typeBytes)
        out.write(data)
        out.write(crcBytes)
    }

    private fun parsePng(bytes: ByteArray): PngArtifactInspection? {
        if (bytes.size < 8) return null
        val bareOut = ByteArrayOutputStream()
        bareOut.write(bytes, 0, 8)
        var pos = 8
        var w = 0
        var h = 0
        var colorType = 6
        val idat = ByteArrayOutputStream()
        var esQpJson = ""
        var hasEsQp = false

        while (pos + 12 <= bytes.size) {
            val len = ByteBuffer.wrap(bytes, pos, 4).int
            val type = String(bytes, pos + 4, 4, Charsets.US_ASCII)
            val dataStart = pos + 8
            val dataEnd = dataStart + len
            if (len < 0 || dataEnd + 4 > bytes.size) return null
            val data = bytes.copyOfRange(dataStart, dataEnd)
            when (type) {
                "IHDR" -> {
                    val bb = ByteBuffer.wrap(data)
                    w = bb.int
                    h = bb.int
                    colorType = data[9].toInt() and 0xff
                    bareOut.write(bytes, pos, 12 + len)
                }
                "IDAT" -> {
                    idat.write(data)
                    bareOut.write(bytes, pos, 12 + len)
                }
                "esQp" -> {
                    hasEsQp = true
                    esQpJson = data.toString(Charsets.UTF_8)
                }
                "IEND" -> {
                    bareOut.write(bytes, pos, 12 + len)
                }
                else -> {
                    bareOut.write(bytes, pos, 12 + len)
                }
            }
            pos = dataEnd + 4
            if (type == "IEND") break
        }
        val channels = if (colorType == 2) 3 else 4
        val rawScanlines = InflaterInputStream(ByteArrayInputStream(idat.toByteArray())).readBytes()
        val stride = w * channels
        val pixels = ByteArray(w * h * channels)
        for (y in 0 until h) {
            val srcOff = y * (stride + 1) + 1
            System.arraycopy(rawScanlines, srcOff, pixels, y * stride, stride)
        }
        val pxSha = EcDsaEncoding.hexEncode(ProofExporter.computeCanonicalPixelsSha256(pixels, w, h, channels))
        val artSha = EcDsaEncoding.hexEncode(sha256(bareOut.toByteArray()))
        val (ph, dh) = PerceptualHashKotlin.compute(pixels, w, h, channels) ?: (0UL to 0UL)
        return PngArtifactInspection(
            width = w,
            height = h,
            channels = channels,
            canonicalPixelsSha256 = pxSha,
            artifactSha256 = artSha,
            phash64 = ph,
            dhash64 = dh,
            hasProof = hasEsQp,
            proofJson = esQpJson,
            hasXmp = false,
        )
    }

    private fun buildOraZip(mergedPng: ByteArray, stackXml: ByteArray, proofJson: ByteArray): ByteArray {
        val out = ByteArrayOutputStream()
        ZipOutputStream(out).use { zip ->
            fun add(name: String, data: ByteArray) {
                zip.putNextEntry(ZipEntry(name).apply { time = 0L })
                zip.write(data)
                zip.closeEntry()
            }
            add("mimetype", "image/openraster".toByteArray(Charsets.UTF_8))
            add("mergedimage.png", mergedPng)
            add("stack.xml", stackXml)
            add("META-INF/esquisse-proof.json", proofJson)
        }
        return out.toByteArray()
    }

    private fun parseOra(bytes: ByteArray): OraArtifactInspection? {
        val entries = LinkedHashMap<String, ByteArray>()
        ZipInputStream(ByteArrayInputStream(bytes)).use { zis ->
            while (true) {
                val e = zis.nextEntry ?: break
                if (!e.isDirectory) {
                    entries[e.name] = zis.readBytes()
                }
                zis.closeEntry()
            }
        }
        val merged = entries["mergedimage.png"] ?: return null
        val pngInfo = parsePng(merged) ?: return null
        val nonProof = entries.filterKeys { it != "META-INF/esquisse-proof.json" }
        val oraSha = computeOraEntriesSha256(nonProof)
        val proofBytes = entries["META-INF/esquisse-proof.json"]
        return OraArtifactInspection(
            width = pngInfo.width,
            height = pngInfo.height,
            canonicalPixelsSha256 = pngInfo.canonicalPixelsSha256,
            oraEntriesSha256 = oraSha,
            phash64 = pngInfo.phash64,
            dhash64 = pngInfo.dhash64,
            hasProof = proofBytes != null,
            proofJson = proofBytes?.toString(Charsets.UTF_8).orEmpty(),
        )
    }

    private fun computeOraEntriesSha256(entries: Map<String, ByteArray>): String {
        val md = MessageDigest.getInstance("SHA-256")
        for ((name, data) in entries.toSortedMap()) {
            md.update(name.toByteArray(Charsets.UTF_8))
            md.update(0)
            md.update(EcDsaEncoding.hexEncode(sha256(data)).toByteArray(Charsets.UTF_8))
            md.update('\n'.code.toByte())
        }
        return EcDsaEncoding.hexEncode(md.digest())
    }

    private fun deflate(raw: ByteArray): ByteArray {
        val deflater = Deflater()
        deflater.setInput(raw)
        deflater.finish()
        val out = ByteArrayOutputStream()
        val buf = ByteArray(1024)
        while (!deflater.finished()) {
            val n = deflater.deflate(buf)
            out.write(buf, 0, n)
        }
        deflater.end()
        return out.toByteArray()
    }

    private fun sha256(data: ByteArray): ByteArray =
        MessageDigest.getInstance("SHA-256").digest(data)

    private fun indexOfSubarray(haystack: ByteArray, needle: ByteArray): Int {
        outer@ for (i in 0..(haystack.size - needle.size)) {
            for (j in needle.indices) {
                if (haystack[i + j] != needle[j]) continue@outer
            }
            return i
        }
        return -1
    }

    companion object {
        private val OTS_MAGIC = byteArrayOf(
            0x00, 0x4F, 0x70, 0x65, 0x6E, 0x54, 0x69, 0x6D,
            0x65, 0x73, 0x74, 0x61, 0x6D, 0x70, 0x73, 0x00,
            0x00, 0x50, 0x72, 0x6F, 0x6F, 0x66, 0x00,
            0xBF.toByte(), 0x89.toByte(), 0xE2.toByte(), 0xE8.toByte(),
            0x84.toByte(), 0xE8.toByte(), 0x92.toByte(), 0x94.toByte(),
        )
    }
}
