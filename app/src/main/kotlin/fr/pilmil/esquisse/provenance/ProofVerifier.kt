package fr.pilmil.esquisse.provenance

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.EsquisseFiles
import fr.pilmil.esquisse.engine.NativeReceiptInspection
import fr.pilmil.esquisse.engine.NativeReplayResult
import fr.pilmil.esquisse.library.SimpleJson
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.Locale
import java.util.zip.ZipInputStream
import kotlin.math.cos

data class PngArtifactInspection(
    val width: Int,
    val height: Int,
    val channels: Int,
    val canonicalPixelsSha256: String,
    val artifactSha256: String,
    val phash64: ULong,
    val dhash64: ULong,
    val hasProof: Boolean,
    val proofJson: String,
    val hasXmp: Boolean,
)

data class OraArtifactInspection(
    val width: Int,
    val height: Int,
    val canonicalPixelsSha256: String,
    val oraEntriesSha256: String,
    val phash64: ULong,
    val dhash64: ULong,
    val hasProof: Boolean,
    val proofJson: String,
)

data class DecodedImagePixels(
    val width: Int,
    val height: Int,
    val channels: Int,
    val pixels: ByteArray,
)

data class ReplayVerifyRequest(
    val journalPath: String,
    val assetsDir: String?,
    val tempWorkDir: String?,
    val canvasW: Int,
    val canvasH: Int,
    val withPaper: Boolean,
    val paperTintArgb: Int,
    val paperGrain: Float,
    val expectedChainHeadSha256: ByteArray?,
    val expectedPixelsSha256: ByteArray?,
    val expectedPhash64: ULong?,
    val expectedDhash64: ULong?,
    val expectedStrokeCount: Long?,
    val expectedTotalSampleCount: Long?,
    val expectedLastSeq: Long?,
    val referencePngPath: String?,
)

interface ProvenanceNativeAdapter {
    fun inspectPng(path: String): PngArtifactInspection?
    fun inspectOra(path: String): OraArtifactInspection?
    fun inspectReceipt(bytes: ByteArray, expectedDigest32: ByteArray): NativeReceiptInspection
    fun replayVerify(request: ReplayVerifyRequest): NativeReplayResult
    fun decodeImagePixels(file: File): DecodedImagePixels?
}

object DefaultProvenanceNativeAdapter : ProvenanceNativeAdapter {
    override fun inspectPng(path: String): PngArtifactInspection? {
        val (rc, json) = EsquisseFiles.provenanceInspectPng(path)
        if (rc != EsquisseConstants.ES_OK || json.isNullOrBlank()) return null
        val root = SimpleJson.parseObjectOrNull(json) ?: return null
        val phash = ShortKeyId.parseHex64OrNull(root["phash_64"] as? String ?: "") ?: 0UL
        val dhash = ShortKeyId.parseHex64OrNull(root["dhash_64"] as? String ?: "") ?: 0UL
        return PngArtifactInspection(
            width = (root["width"] as? Number)?.toInt() ?: 0,
            height = (root["height"] as? Number)?.toInt() ?: 0,
            channels = (root["channels"] as? Number)?.toInt() ?: 4,
            canonicalPixelsSha256 = (root["canonical_pixels_sha256"] as? String)?.lowercase(Locale.ROOT).orEmpty(),
            artifactSha256 = (root["artifact_sha256"] as? String)?.lowercase(Locale.ROOT).orEmpty(),
            phash64 = phash,
            dhash64 = dhash,
            hasProof = (root["has_proof"] as? Boolean) ?: false,
            proofJson = (root["proof_json"] as? String).orEmpty(),
            hasXmp = (root["has_xmp"] as? Boolean) ?: false,
        )
    }

    override fun inspectOra(path: String): OraArtifactInspection? {
        val (rc, json) = EsquisseFiles.provenanceInspectOra(path)
        if (rc != EsquisseConstants.ES_OK || json.isNullOrBlank()) return null
        val root = SimpleJson.parseObjectOrNull(json) ?: return null
        val phash = ShortKeyId.parseHex64OrNull(root["phash_64"] as? String ?: "") ?: 0UL
        val dhash = ShortKeyId.parseHex64OrNull(root["dhash_64"] as? String ?: "") ?: 0UL
        return OraArtifactInspection(
            width = (root["width"] as? Number)?.toInt() ?: 0,
            height = (root["height"] as? Number)?.toInt() ?: 0,
            canonicalPixelsSha256 = (root["canonical_pixels_sha256"] as? String)?.lowercase(Locale.ROOT).orEmpty(),
            oraEntriesSha256 = (root["ora_entries_sha256"] as? String)?.lowercase(Locale.ROOT).orEmpty(),
            phash64 = phash,
            dhash64 = dhash,
            hasProof = (root["has_proof"] as? Boolean) ?: false,
            proofJson = (root["proof_json"] as? String).orEmpty(),
        )
    }

    override fun inspectReceipt(bytes: ByteArray, expectedDigest32: ByteArray): NativeReceiptInspection =
        EsquisseFiles.provenanceInspectReceipt(bytes, expectedDigest32)

    override fun replayVerify(request: ReplayVerifyRequest): NativeReplayResult =
        EsquisseFiles.provenanceReplayVerify(
            journalPath = request.journalPath,
            assetsDir = request.assetsDir,
            tempWorkDir = request.tempWorkDir,
            canvasW = request.canvasW,
            canvasH = request.canvasH,
            withPaper = request.withPaper,
            paperTintArgb = request.paperTintArgb,
            paperGrain = request.paperGrain,
            expectedChainHeadSha256 = request.expectedChainHeadSha256,
            expectedPixelsSha256 = request.expectedPixelsSha256,
            expectedPhash64 = request.expectedPhash64?.toLong(),
            expectedDhash64 = request.expectedDhash64?.toLong(),
            expectedStrokeCount = request.expectedStrokeCount,
            expectedTotalSampleCount = request.expectedTotalSampleCount,
            expectedLastSeq = request.expectedLastSeq,
            referencePngPath = request.referencePngPath,
        )

    override fun decodeImagePixels(file: File): DecodedImagePixels? {
        val opts = BitmapFactory.Options().apply {
            inPreferredConfig = Bitmap.Config.ARGB_8888
            inPremultiplied = false
        }
        val bmp = BitmapFactory.decodeFile(file.absolutePath, opts) ?: return null
        return try {
            val w = bmp.width
            val h = bmp.height
            if (w <= 0 || h <= 0) return null
            val argb = IntArray(w * h)
            bmp.getPixels(argb, 0, w, 0, 0, w, h)
            val rgba = ByteArray(w * h * 4)
            for (i in argb.indices) {
                val px = argb[i]
                val off = i * 4
                rgba[off + 0] = ((px ushr 16) and 0xff).toByte()
                rgba[off + 1] = ((px ushr 8) and 0xff).toByte()
                rgba[off + 2] = (px and 0xff).toByte()
                rgba[off + 3] = ((px ushr 24) and 0xff).toByte()
            }
            DecodedImagePixels(w, h, 4, rgba)
        } finally {
            bmp.recycle()
        }
    }
}

/**
 * Calcul pur Kotlin des empreintes perceptuelles `pHash_64` et `dHash_64` selon la spécification
 * normative de `PerceptualHash.hpp` (parité C++17 / JS IEEE-754).
 */
object PerceptualHashKotlin {
    const val DEFAULT_PHASH_MAX_DIST = 8
    const val DEFAULT_DHASH_MAX_DIST = 10

    fun compute(pixels: ByteArray, width: Int, height: Int, channels: Int): Pair<ULong, ULong>? {
        if (width <= 0 || height <= 0 || (channels != 3 && channels != 4)) return null
        if (pixels.size < width * height * channels) return null

        val pSum = LongArray(32 * 32)
        val pCnt = IntArray(32 * 32)
        val dSum = LongArray(9 * 8)
        val dCnt = IntArray(9 * 8)

        val pXIdx = IntArray(width) { x -> mapAxis(x, width, 32) }
        val dXIdx = IntArray(width) { x -> mapAxis(x, width, 9) }

        for (y in 0 until height) {
            val py = mapAxis(y, height, 32)
            val dy = mapAxis(y, height, 8)
            val rowOff = y * width * channels
            for (x in 0 until width) {
                val off = rowOff + x * channels
                val lum = luminanceBt601(pixels, off, channels)
                val pCell = py * 32 + pXIdx[x]
                pSum[pCell] += lum
                pCnt[pCell]++
                val dCell = dy * 9 + dXIdx[x]
                dSum[dCell] += lum
                dCnt[dCell]++
            }
        }

        // Si W < GW ou H < GH, les cellules non touchées échantillonnent le pixel le plus proche.
        if (width < 32 || height < 32) {
            fillSmallGrid(pixels, width, height, channels, 32, 32, pSum, pCnt)
        }
        if (width < 9 || height < 8) {
            fillSmallGrid(pixels, width, height, channels, 9, 8, dSum, dCnt)
        }

        val g32 = DoubleArray(32 * 32) { i ->
            if (pCnt[i] > 0) pSum[i].toDouble() / pCnt[i].toDouble() else 0.0
        }
        val rowDct = DoubleArray(32 * 8)
        for (y in 0 until 32) {
            for (u in 0 until 8) {
                var acc = 0.0
                for (x in 0 until 32) {
                    acc += g32[y * 32 + x] * cos(Math.PI * (2 * x + 1) * u / 64.0)
                }
                rowDct[y * 8 + u] = acc
            }
        }
        val dct = DoubleArray(64)
        val ac = DoubleArray(63)
        var acIdx = 0
        for (v in 0 until 8) {
            for (u in 0 until 8) {
                var acc = 0.0
                for (y in 0 until 32) {
                    acc += rowDct[y * 8 + u] * cos(Math.PI * (2 * y + 1) * v / 64.0)
                }
                dct[v * 8 + u] = acc
                if (u != 0 || v != 0) {
                    ac[acIdx++] = acc
                }
            }
        }
        ac.sort()
        val median = ac[31]
        var phash = 0UL
        for (v in 0 until 8) {
            for (u in 0 until 8) {
                if (u == 0 && v == 0) continue
                if (dct[v * 8 + u] > median) {
                    phash = phash or (1UL shl (v * 8 + u))
                }
            }
        }

        val g9x8 = DoubleArray(9 * 8) { i ->
            if (dCnt[i] > 0) dSum[i].toDouble() / dCnt[i].toDouble() else 0.0
        }
        var dhash = 0UL
        for (y in 0 until 8) {
            for (x in 0 until 8) {
                if (g9x8[y * 9 + x] > g9x8[y * 9 + x + 1]) {
                    dhash = dhash or (1UL shl (y * 8 + x))
                }
            }
        }
        return phash to dhash
    }

    private fun mapAxis(coord: Int, size: Int, grid: Int): Int {
        if (size < grid) return ((coord * grid) / size).coerceIn(0, grid - 1)
        return ((coord.toLong() * grid.toLong()) / size.toLong()).toInt().coerceIn(0, grid - 1)
    }

    private fun fillSmallGrid(
        pixels: ByteArray,
        width: Int,
        height: Int,
        channels: Int,
        gw: Int,
        gh: Int,
        sum: LongArray,
        cnt: IntArray,
    ) {
        sum.fill(0L)
        cnt.fill(0)
        for (by in 0 until gh) {
            val sy = if (height < gh) {
                ((2 * by + 1) * height) / (2 * gh)
            } else {
                (by * height) / gh
            }.coerceIn(0, height - 1)
            for (bx in 0 until gw) {
                val sx = if (width < gw) {
                    ((2 * bx + 1) * width) / (2 * gw)
                } else {
                    (bx * width) / gw
                }.coerceIn(0, width - 1)
                val off = (sy * width + sx) * channels
                sum[by * gw + bx] = luminanceBt601(pixels, off, channels)
                cnt[by * gw + bx] = 1
            }
        }
    }

    private fun luminanceBt601(pixels: ByteArray, off: Int, channels: Int): Long {
        val r = pixels[off].toInt() and 0xff
        val g = pixels[off + 1].toInt() and 0xff
        val b = pixels[off + 2].toInt() and 0xff
        val rOut: Int
        val gOut: Int
        val bOut: Int
        if (channels == 4) {
            val a = pixels[off + 3].toInt() and 0xff
            rOut = (r * a + 255 * (255 - a) + 127) / 255
            gOut = (g * a + 255 * (255 - a) + 127) / 255
            bOut = (b * a + 255 * (255 - a) + 127) / 255
        } else {
            rOut = r
            gOut = g
            bOut = b
        }
        return (299L * rOut + 587L * gOut + 114L * bOut + 500L) / 1000L
    }
}

data class VerificationReport(
    val verdict: ProvenanceVerdict,
    val reason: String = "",
    val trustStatus: KeyTrustStatus = KeyTrustStatus.NONE,
    val artistName: String? = null,
    val deviceShortId: String = "",
    val deviceFingerprintSha256: String = "",
    val masterShortId: String? = null,
    val masterFingerprintSha256: String? = null,
    val keyBacking: ProvenanceKeyBacking = ProvenanceKeyBacking.UNKNOWN,
    val phashDistance: Int? = null,
    val dhashDistance: Int? = null,
    val timestampReceipts: List<TimestampReceiptInfo> = emptyList(),
    val replayVerdict: ProvenanceVerdict? = null,
    val manifestSummary: Map<String, Any?>? = null,
)

/**
 * Vérificateur hors ligne Niveau 1 (signature ES256, PNG/ORA/copie perceptuelle, certificat
 * 2 niveaux, révocation post-perte, `.esqkey.json`, `ESQKEY1|...`, reçus `.tsr`/`.ots`) et
 * Niveau 2 (extraction sécurisée anti-zip-slip et rejeu CPU via `es_provenance_replay_verify`).
 */
class ProofVerifier(
    private val native: ProvenanceNativeAdapter = DefaultProvenanceNativeAdapter,
    private val tempRootDir: File? = null,
) {
    fun verify(
        artifactFile: File,
        companionProofFile: File? = null,
        trustedKeysStore: TrustedKeysStore? = null,
        expectedKeyReference: String? = null,
        extraKeyCardsJson: List<String> = emptyList(),
        extraReceipts: List<ByteArray> = emptyList(),
        runLevel2Replay: Boolean = true,
    ): VerificationReport {
        if (!artifactFile.isFile) {
            return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "Fichier introuvable")
        }

        val head = readHeaderBytes(artifactFile, 24)
        val isPng = head.size >= 8 &&
            head[0] == 0x89.toByte() && head[1] == 0x50.toByte() &&
            head[2] == 0x4e.toByte() && head[3] == 0x47.toByte()
        val isZip = head.size >= 4 && head[0] == 0x50.toByte() && head[1] == 0x4b.toByte()

        var pngInfo: PngArtifactInspection? = null
        var oraInfo: OraArtifactInspection? = null
        var envelopeJson: String? = null
        var bundleData: ExtractedProofBundle? = null
        var isImageFile = false

        if (isPng) {
            isImageFile = true
            pngInfo = native.inspectPng(artifactFile.absolutePath)
                ?: return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "PNG invalide")
            if (pngInfo.hasProof) {
                envelopeJson = pngInfo.proofJson
            }
        } else if (isZip) {
            if (artifactFile.length() > MAX_ZIP_TOTAL_BYTES) {
                return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "Archive trop volumineuse")
            }
            val zipBytes = runCatching { artifactFile.readBytes() }.getOrNull()
                ?: return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "Lecture archive impossible")
            val parsedBundle = readProofZipSafely(zipBytes)
            if (parsedBundle != null) {
                bundleData = parsedBundle
                envelopeJson = parsedBundle.envelopeJson
            } else {
                oraInfo = native.inspectOra(artifactFile.absolutePath)
                    ?: return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "Archive ORA/ZIP invalide")
                isImageFile = true
                if (oraInfo.hasProof) {
                    envelopeJson = oraInfo.proofJson
                }
            }
        } else if (isLikelyJsonFile(artifactFile)) {
            if (artifactFile.length() > MAX_JSON_BYTES) {
                return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "Fichier JSON trop volumineux")
            }
            envelopeJson = runCatching { artifactFile.readText(Charsets.UTF_8) }.getOrNull()
        } else {
            isImageFile = true
        }

        if (companionProofFile != null) {
            if (!companionProofFile.isFile) {
                return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "Preuve séparée introuvable")
            }
            val compHead = readHeaderBytes(companionProofFile, 4)
            val compIsZip = compHead.size >= 4 && compHead[0] == 0x50.toByte() && compHead[1] == 0x4b.toByte()
            val maxCompBytes = if (compIsZip) MAX_ZIP_TOTAL_BYTES else MAX_JSON_BYTES
            if (companionProofFile.length() > maxCompBytes) {
                return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "Preuve séparée trop volumineuse")
            }
            val compBytes = runCatching { companionProofFile.readBytes() }.getOrNull()
                ?: return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "Lecture preuve séparée impossible")
            if (compIsZip) {
                val parsed = readProofZipSafely(compBytes)
                    ?: return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "Paquet .esqproof invalide")
                bundleData = parsed
                envelopeJson = parsed.envelopeJson
            } else {
                envelopeJson = compBytes.toString(Charsets.UTF_8)
            }
        }

        val rawEnvelopeJson = envelopeJson?.takeIf { it.isNotBlank() }
            ?: return VerificationReport(ProvenanceVerdict.NO_PROOF_FOUND, "Aucune preuve détectée")

        val envelope = ProvenanceEnvelope.parseOrNull(rawEnvelopeJson)
            ?: return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "Enveloppe JSON invalide")

        val manifestBytes = EcDsaEncoding.base64UrlDecodeOrNull(envelope.manifestUtf8B64)
            ?: return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "manifest_utf8_b64 invalide")
        if (manifestBytes.isEmpty()) {
            return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "Manifeste vide")
        }

        val actualManifestSha = AndroidKeystoreSigner.sha256Hex(manifestBytes)
        if (envelope.manifestSha256.isNotBlank() &&
            !envelope.manifestSha256.equals(actualManifestSha, ignoreCase = true)
        ) {
            return VerificationReport(ProvenanceVerdict.INVALID_SIGNATURE, "manifest_sha256 incohérent")
        }

        val sigObj = envelope.signature
        val spkiBytes = EcDsaEncoding.base64UrlDecodeOrNull(sigObj.publicKeySpkiB64)
            ?: return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "Clé publique SPKI invalide")
        val sigRaw64 = EcDsaEncoding.base64UrlDecodeOrNull(sigObj.sigB64)
            ?: return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "Signature base64url invalide")
        if (spkiBytes.isEmpty() || sigRaw64.size != EcDsaEncoding.P256_IEEE_SIG_BYTES) {
            return VerificationReport(ProvenanceVerdict.INVALID_FORMAT, "Taille clé ou signature invalide")
        }

        val deviceFpHex = AndroidKeystoreSigner.sha256Hex(spkiBytes)
        val deviceShortId = ShortKeyId.fromFingerprintHex(deviceFpHex) ?: "ESQ-0000-0000-0000"
        if (sigObj.keyFingerprintSha256.isNotBlank() &&
            !sigObj.keyFingerprintSha256.equals(deviceFpHex, ignoreCase = true)
        ) {
            return VerificationReport(
                verdict = ProvenanceVerdict.INVALID_SIGNATURE,
                reason = "key_fingerprint_sha256 incohérent",
                deviceShortId = deviceShortId,
                deviceFingerprintSha256 = deviceFpHex,
            )
        }

        val expectedProofDigest = computeProofDigestBytes(manifestBytes, sigRaw64)
        val expectedProofDigestHex = EcDsaEncoding.hexEncode(expectedProofDigest)
        if (envelope.proofDigestSha256.isNotBlank() &&
            !envelope.proofDigestSha256.equals(expectedProofDigestHex, ignoreCase = true)
        ) {
            return VerificationReport(
                verdict = ProvenanceVerdict.INVALID_SIGNATURE,
                reason = "proof_digest_sha256 incohérent",
                deviceShortId = deviceShortId,
                deviceFingerprintSha256 = deviceFpHex,
            )
        }

        if (sigObj.alg != "ES256" ||
            !AndroidKeystoreSigner.verifyEs256(spkiBytes, sigRaw64, ProvenanceDomains.SIGNATURE, manifestBytes)
        ) {
            return VerificationReport(
                verdict = ProvenanceVerdict.INVALID_SIGNATURE,
                reason = "Signature ECDSA P-256 invalide",
                deviceShortId = deviceShortId,
                deviceFingerprintSha256 = deviceFpHex,
            )
        }

        // Vérification 2 niveaux : certificat d'appareil signé par la Clé d'atelier
        var masterFpHex: String? = null
        var masterShortId: String? = null
        val artistId = sigObj.artistIdentity
        if (artistId != null) {
            val masterVerifyError = verifyArtistIdentity(artistId, deviceFpHex)
            if (masterVerifyError != null) {
                return VerificationReport(
                    verdict = ProvenanceVerdict.INVALID_SIGNATURE,
                    reason = masterVerifyError,
                    deviceShortId = deviceShortId,
                    deviceFingerprintSha256 = deviceFpHex,
                )
            }
            masterFpHex = artistId.masterFingerprintSha256.lowercase(Locale.ROOT)
            masterShortId = ShortKeyId.fromFingerprintHex(masterFpHex) ?: artistId.masterShortId
        }

        val manifestJson = SimpleJson.parseObjectOrNull(manifestBytes.toString(Charsets.UTF_8))
            ?: return VerificationReport(
                verdict = ProvenanceVerdict.INVALID_FORMAT,
                reason = "Manifeste JSON invalide",
                deviceShortId = deviceShortId,
                deviceFingerprintSha256 = deviceFpHex,
                masterShortId = masterShortId,
                masterFingerprintSha256 = masterFpHex,
            )

        @Suppress("UNCHECKED_CAST")
        val artMap = manifestJson["artifact"] as? Map<String, Any?>
        @Suppress("UNCHECKED_CAST")
        val renderMap = manifestJson["render"] as? Map<String, Any?>
        @Suppress("UNCHECKED_CAST")
        val phMap = renderMap?.get("perceptual_hashes") as? Map<String, Any?>
        @Suppress("UNCHECKED_CAST")
        val journalMap = manifestJson["journal"] as? Map<String, Any?>
        @Suppress("UNCHECKED_CAST")
        val statsMap = manifestJson["session_stats"] as? Map<String, Any?>

        // Liaison contenu / pixels / empreintes perceptuelles
        var exactFailed = false
        var perceptualMatch = false
        var phashDist: Int? = null
        var dhashDist: Int? = null

        val expPhash = ShortKeyId.parseHex64OrNull(phMap?.get("phash_64") as? String ?: "")
        val expDhash = ShortKeyId.parseHex64OrNull(phMap?.get("dhash_64") as? String ?: "")
        val expPixels = (renderMap?.get("canonical_pixels_sha256") as? String)?.lowercase(Locale.ROOT).orEmpty()

        val isProofOnlyMain = companionProofFile == null &&
            (bundleData != null || (pngInfo == null && oraInfo == null && !isImageFile))
        if (pngInfo != null) {
            val expArt = (artMap?.get("artifact_sha256") as? String)?.lowercase(Locale.ROOT).orEmpty()
            if (expArt.isEmpty() && expPixels.isEmpty()) exactFailed = true
            if (expArt.isNotEmpty() && pngInfo.artifactSha256 != expArt) exactFailed = true
            if (expPixels.isNotEmpty() && pngInfo.canonicalPixelsSha256 != expPixels) exactFailed = true
            if (expPhash != null && expDhash != null) {
                phashDist = ShortKeyId.hammingDistance(pngInfo.phash64, expPhash)
                dhashDist = ShortKeyId.hammingDistance(pngInfo.dhash64, expDhash)
                perceptualMatch = phashDist <= PerceptualHashKotlin.DEFAULT_PHASH_MAX_DIST &&
                    dhashDist <= PerceptualHashKotlin.DEFAULT_DHASH_MAX_DIST
            }
        } else if (oraInfo != null) {
            val expOra = (artMap?.get("ora_entries_sha256") as? String)?.lowercase(Locale.ROOT).orEmpty()
            if (expOra.isEmpty() && expPixels.isEmpty()) exactFailed = true
            if (expOra.isNotEmpty() && oraInfo.oraEntriesSha256 != expOra) exactFailed = true
            if (expPixels.isNotEmpty() && oraInfo.canonicalPixelsSha256 != expPixels) exactFailed = true
        } else if (!isProofOnlyMain) {
            val expArt = (artMap?.get("artifact_sha256") as? String)?.lowercase(Locale.ROOT).orEmpty()
            val actualArt = runCatching { EcDsaEncoding.hexEncode(ProofExporter.sha256File(artifactFile)) }.getOrDefault("")
            if (expArt.isNotEmpty() && actualArt == expArt) {
                exactFailed = false
            } else {
                // Copie image recompressée (JPEG, WebP, etc.) ou fichier binaire non lié comparé avec preuve séparée
                exactFailed = true
                val decoded = native.decodeImagePixels(artifactFile)
                if (decoded != null && expPhash != null && expDhash != null) {
                    val hashes = PerceptualHashKotlin.compute(
                        decoded.pixels, decoded.width, decoded.height, decoded.channels,
                    )
                    if (hashes != null) {
                        phashDist = ShortKeyId.hammingDistance(hashes.first, expPhash)
                        dhashDist = ShortKeyId.hammingDistance(hashes.second, expDhash)
                        perceptualMatch = phashDist <= PerceptualHashKotlin.DEFAULT_PHASH_MAX_DIST &&
                            dhashDist <= PerceptualHashKotlin.DEFAULT_DHASH_MAX_DIST
                    }
                }
            }
        }

        // Confiance (QR ESQKEY1|..., ID court, empreinte, carnet local, fiches .esqkey.json, revoked_devices)
        val trust = evaluateTrust(
            deviceFpHex = deviceFpHex,
            deviceShortId = deviceShortId,
            masterFpHex = masterFpHex,
            masterShortId = masterShortId,
            trustedKeysStore = trustedKeysStore,
            expectedKeyReference = expectedKeyReference,
            extraKeyCardsJson = extraKeyCardsJson,
        )

        // Inspection des reçus d'horodatage (.tsr / .ots)
        val inspectedReceipts = ArrayList<TimestampReceiptInfo>()
        var invalidReceiptReason: String? = null
        for (ts in envelope.externalTimestamps) {
            val raw = EcDsaEncoding.base64UrlDecodeOrNull(ts.receiptB64)
            if (raw == null || raw.isEmpty()) {
                invalidReceiptReason = "Reçu embarqué base64url invalide"
                inspectedReceipts += TimestampReceiptInfo(ts.kind, false, expectedProofDigestHex, ts.declaredGenTimeUtc, invalidReceiptReason)
            } else {
                val info = inspectAndConvertReceipt(raw, expectedProofDigest, expectedProofDigestHex)
                inspectedReceipts += info
                if (!info.valid && invalidReceiptReason == null) invalidReceiptReason = info.reason
            }
        }
        bundleData?.timestamps?.forEach { (name, bytes) ->
            val info = inspectAndConvertReceipt(bytes, expectedProofDigest, expectedProofDigestHex)
            inspectedReceipts += info
            if (!info.valid && invalidReceiptReason == null) {
                invalidReceiptReason = "Reçu invalide ($name) : ${info.reason}"
            }
        }
        for (bytes in extraReceipts) {
            val info = inspectAndConvertReceipt(bytes, expectedProofDigest, expectedProofDigestHex)
            inspectedReceipts += info
            if (!info.valid && invalidReceiptReason == null) invalidReceiptReason = info.reason
        }

        // Niveau 2 : rejeu déterministe CPU si journal.bin est présent
        var replayVerdict: ProvenanceVerdict? = null
        var replayReason: String? = null
        if (runLevel2Replay && bundleData?.journalBytes != null) {
            val (rv, rReason) = runLevel2Replay(
                bundle = bundleData,
                renderMap = renderMap,
                journalMap = journalMap,
                statsMap = statsMap,
                expPhash = expPhash,
                expDhash = expDhash,
                referencePngPath = if (pngInfo != null) artifactFile.absolutePath else null,
            )
            replayVerdict = rv
            replayReason = rReason
        }

        val finalVerdict: ProvenanceVerdict
        val finalReason: String
        when {
            trust.status == KeyTrustStatus.REVOKED -> {
                finalVerdict = ProvenanceVerdict.KEY_REVOKED
                finalReason = "Clé révoquée"
            }
            trust.status == KeyTrustStatus.MISMATCH -> {
                finalVerdict = ProvenanceVerdict.TAMPERED_CONTENT
                finalReason = "L'identité attendue ne correspond pas à la signature"
            }
            invalidReceiptReason != null -> {
                finalVerdict = ProvenanceVerdict.INVALID_RECEIPT
                finalReason = invalidReceiptReason
            }
            replayVerdict != null &&
                replayVerdict != ProvenanceVerdict.VERIFIED_FULL &&
                replayVerdict != ProvenanceVerdict.VERIFIED_REPLAY_ROUNDING_TOLERANCE -> {
                finalVerdict = ProvenanceVerdict.TAMPERED_CONTENT
                finalReason = replayReason ?: "Échec du rejeu déterministe Niveau 2"
            }
            exactFailed -> {
                if (perceptualMatch && oraInfo == null && !(pngInfo != null && companionProofFile == null)) {
                    finalVerdict = ProvenanceVerdict.VERIFIED_PERCEPTUAL_COPY
                    finalReason = "Correspondance visuelle (copie recompressée)"
                } else {
                    finalVerdict = ProvenanceVerdict.TAMPERED_CONTENT
                    finalReason = "Empreinte fichier ou pixels modifiée"
                }
            }
            trust.status == KeyTrustStatus.NONE -> {
                finalVerdict = ProvenanceVerdict.VERIFIED_UNTRUSTED_KEY
                finalReason = "Signature valide, clé non confirmée"
            }
            replayVerdict == ProvenanceVerdict.VERIFIED_FULL -> {
                finalVerdict = ProvenanceVerdict.VERIFIED_FULL
                finalReason = ""
            }
            replayVerdict == ProvenanceVerdict.VERIFIED_REPLAY_ROUNDING_TOLERANCE -> {
                finalVerdict = ProvenanceVerdict.VERIFIED_REPLAY_ROUNDING_TOLERANCE
                finalReason = ""
            }
            else -> {
                finalVerdict = ProvenanceVerdict.VERIFIED_EXACT
                finalReason = ""
            }
        }

        return VerificationReport(
            verdict = finalVerdict,
            reason = finalReason,
            trustStatus = trust.status,
            artistName = trust.artistName,
            deviceShortId = deviceShortId,
            deviceFingerprintSha256 = deviceFpHex,
            masterShortId = masterShortId,
            masterFingerprintSha256 = masterFpHex,
            keyBacking = sigObj.keyBacking,
            phashDistance = phashDist,
            dhashDistance = dhashDist,
            timestampReceipts = inspectedReceipts,
            replayVerdict = replayVerdict,
            manifestSummary = manifestJson,
        )
    }

    private fun verifyArtistIdentity(artistId: ArtistIdentityProof, deviceFpHex: String): String? {
        val masterSpki = EcDsaEncoding.base64UrlDecodeOrNull(artistId.masterPublicKeySpkiB64)
            ?: return "Clé publique maître invalide"
        if (masterSpki.isEmpty()) return "Clé publique maître vide"
        val actualMasterFp = AndroidKeystoreSigner.sha256Hex(masterSpki)
        if (!actualMasterFp.equals(artistId.masterFingerprintSha256, ignoreCase = true)) {
            return "master_fingerprint_sha256 incohérent"
        }
        val certPayload = EcDsaEncoding.base64UrlDecodeOrNull(artistId.deviceSealCert.payloadUtf8B64)
            ?: return "Certificat d'appareil base64url invalide"
        val certSig = EcDsaEncoding.base64UrlDecodeOrNull(artistId.deviceSealCert.sigB64)
            ?: return "Signature du certificat d'appareil invalide"
        if (!AndroidKeystoreSigner.verifyEs256(
                masterSpki,
                certSig,
                ProvenanceDomains.DEVICE_CERT,
                certPayload,
            )
        ) {
            return "Signature du certificat d'appareil invalide"
        }
        val certJson = SimpleJson.parseObjectOrNull(certPayload.toString(Charsets.UTF_8))
            ?: return "JSON du certificat d'appareil invalide"
        val certDevFp = (certJson["device_fingerprint_sha256"] as? String)?.lowercase(Locale.ROOT)
        val certMasterFp = (certJson["master_fingerprint_sha256"] as? String)?.lowercase(Locale.ROOT)
        if (certDevFp != deviceFpHex || certMasterFp != actualMasterFp) {
            return "Empreintes du certificat d'appareil incohérentes"
        }
        return null
    }

    @Suppress("UNCHECKED_CAST")
    private fun evaluateTrust(
        deviceFpHex: String,
        deviceShortId: String,
        masterFpHex: String?,
        masterShortId: String?,
        trustedKeysStore: TrustedKeysStore?,
        expectedKeyReference: String?,
        extraKeyCardsJson: List<String>,
    ): KeyTrustEvaluation {
        var artistName: String? = null
        var status = KeyTrustStatus.NONE
        var rotatedFrom: String? = null

        val parsedCards = ArrayList<Map<String, Any?>>()
        val compatCards = ArrayList<ProvenanceKeyCard>()
        for (raw in extraKeyCardsJson) {
            val trimmed = raw.trim()
            if (trimmed.isEmpty()) continue
            val obj = SimpleJson.parseObjectOrNull(trimmed)
            if (obj != null) {
                val list = obj["keys"] as? List<*>
                if (list != null) {
                    list.mapNotNull { it as? Map<String, Any?> }.forEach { parsedCards.add(it) }
                } else {
                    parsedCards.add(obj)
                }
            }
        }

        // 1. Vérifie d'abord les révocations signées (`revocation` et `revoked_devices`) dans les fiches
        for (cardMap in parsedCards) {
            val cSpkiB64 = cardMap["public_key_spki_b64"] as? String ?: continue
            val cSpki = EcDsaEncoding.base64UrlDecodeOrNull(cSpkiB64) ?: continue
            val cFp = AndroidKeystoreSigner.sha256Hex(cSpki)
            val cArtist = (cardMap["artist_name"] as? String)?.trim()?.ifBlank { null }

            if (masterFpHex != null && cFp == masterFpHex) {
                val revokedDevices = cardMap["revoked_devices"] as? List<*>
                if (revokedDevices != null) {
                    for (rawRd in revokedDevices) {
                        val rd = rawRd as? Map<String, Any?> ?: continue
                        val payloadB64 = rd["payload_utf8_b64"] as? String ?: continue
                        val sigB64 = rd["sig_b64"] as? String ?: continue
                        val payload = EcDsaEncoding.base64UrlDecodeOrNull(payloadB64) ?: continue
                        val sig = EcDsaEncoding.base64UrlDecodeOrNull(sigB64) ?: continue
                        if (AndroidKeystoreSigner.verifyEs256(cSpki, sig, ProvenanceDomains.KEY_REVOKE, payload)) {
                            val payloadStr = payload.toString(Charsets.UTF_8)
                            val payloadJson = SimpleJson.parseObjectOrNull(payloadStr)
                            val matchesDevice = if (payloadJson != null) {
                                val targetFp = ((payloadJson["revoked_device_fingerprint_sha256"] as? String)
                                    ?: (payloadJson["device_fingerprint_sha256"] as? String))
                                    ?.lowercase(Locale.ROOT)
                                targetFp == deviceFpHex
                            } else {
                                payloadStr.lowercase(Locale.ROOT).startsWith("revoke:$deviceFpHex")
                            }
                            if (matchesDevice) {
                                return KeyTrustEvaluation(
                                    status = KeyTrustStatus.REVOKED,
                                    shortId = masterShortId ?: deviceShortId,
                                    fingerprintSha256 = masterFpHex,
                                    artistName = cArtist ?: artistName,
                                )
                            }
                        }
                    }
                }
            }

            ProvenanceKeyCard.parseOrNull(SimpleJson.formatCompactObject(cardMap))?.let { compatCards.add(it) }
            val revokedFlag = (cardMap["revoked"] as? Boolean) ?: false
            val revMap = cardMap["revocation"] as? Map<String, Any?>
            val revValid = if (revMap != null) {
                val p = EcDsaEncoding.base64UrlDecodeOrNull(revMap["payload_utf8_b64"] as? String ?: "")
                val s = EcDsaEncoding.base64UrlDecodeOrNull(revMap["sig_b64"] as? String ?: "")
                p != null && s != null && AndroidKeystoreSigner.verifyEs256(cSpki, s, ProvenanceDomains.KEY_REVOKE, p)
            } else {
                false
            }
            val cardRevoked = revokedFlag || revValid
            if (cFp == deviceFpHex || (masterFpHex != null && cFp == masterFpHex)) {
                if (cArtist != null && artistName == null) artistName = cArtist
                if (cardRevoked) {
                    return KeyTrustEvaluation(
                        status = KeyTrustStatus.REVOKED,
                        shortId = if (cFp == masterFpHex && masterShortId != null) masterShortId else deviceShortId,
                        fingerprintSha256 = cFp,
                        artistName = cArtist ?: artistName,
                    )
                }
                if (status == KeyTrustStatus.NONE) status = KeyTrustStatus.TRUSTED_EXACT
            }

            val rotMap = cardMap["rotation"] as? Map<String, Any?>
            if (!cardRevoked && rotMap != null && status == KeyTrustStatus.NONE) {
                val newSpki = EcDsaEncoding.base64UrlDecodeOrNull(rotMap["new_public_key_spki_b64"] as? String ?: "")
                val rotPayload = EcDsaEncoding.base64UrlDecodeOrNull(rotMap["payload_utf8_b64"] as? String ?: "")
                val rotSig = EcDsaEncoding.base64UrlDecodeOrNull(rotMap["sig_b64"] as? String ?: "")
                if (newSpki != null && rotPayload != null && rotSig != null &&
                    AndroidKeystoreSigner.verifyEs256(cSpki, rotSig, ProvenanceDomains.KEY_ROTATE, rotPayload)
                ) {
                    val newFp = AndroidKeystoreSigner.sha256Hex(newSpki)
                    if (TrustedKeysStore.rotationPayloadBindsNewKey(rotPayload, cFp, newFp) &&
                        (newFp == deviceFpHex || (masterFpHex != null && newFp == masterFpHex))
                    ) {
                        status = KeyTrustStatus.TRUSTED_ROTATED
                        rotatedFrom = ShortKeyId.fromFingerprintHex(cFp)
                        if (cArtist != null && artistName == null) artistName = cArtist
                    }
                }
            }
        }

        // 2. Carnet local TrustedKeysStore (appareil puis maître)
        if (trustedKeysStore != null) {
            val devEval = trustedKeysStore.evaluateKey(deviceFpHex, extraKeyCards = compatCards)
            if (devEval.status == KeyTrustStatus.REVOKED) return devEval
            if (masterFpHex != null) {
                val masterEval = trustedKeysStore.evaluateKey(masterFpHex, extraKeyCards = compatCards)
                if (masterEval.status == KeyTrustStatus.REVOKED) return masterEval
                if (status == KeyTrustStatus.NONE && masterEval.status != KeyTrustStatus.NONE) {
                    status = masterEval.status
                    rotatedFrom = masterEval.rotatedFromShortId
                    if (masterEval.artistName != null && artistName == null) artistName = masterEval.artistName
                }
            }
            if (status == KeyTrustStatus.NONE && devEval.status != KeyTrustStatus.NONE) {
                status = devEval.status
                rotatedFrom = devEval.rotatedFromShortId
                if (devEval.artistName != null && artistName == null) artistName = devEval.artistName
            }
        }

        // 3. Référence explicite saisie ou scannée (`ESQKEY1|...`, ID court ou SHA-256)
        if (!expectedKeyReference.isNullOrBlank()) {
            val qr = QrKeyPayloadCodec.parseOrNull(expectedKeyReference)
            if (qr != null) {
                val matched = qr.fingerprintSha256 == deviceFpHex ||
                    (masterFpHex != null && qr.fingerprintSha256 == masterFpHex)
                if (!matched) {
                    return KeyTrustEvaluation(
                        status = KeyTrustStatus.MISMATCH,
                        shortId = masterShortId ?: deviceShortId,
                        fingerprintSha256 = masterFpHex ?: deviceFpHex,
                        artistName = artistName,
                    )
                }
                status = KeyTrustStatus.TRUSTED_EXACT
                if (qr.artistName.isNotBlank()) artistName = qr.artistName
            } else {
                val clean = expectedKeyReference.trim()
                val normShort = ShortKeyId.normalizeOrNull(clean)
                val matched = if (normShort != null) {
                    normShort == deviceShortId || (masterShortId != null && normShort == masterShortId)
                } else {
                    val hexClean = clean.replace(Regex("\\s+"), "").lowercase(Locale.ROOT)
                    hexClean.length == 64 && (hexClean == deviceFpHex || (masterFpHex != null && hexClean == masterFpHex))
                }
                if (!matched) {
                    return KeyTrustEvaluation(
                        status = KeyTrustStatus.MISMATCH,
                        shortId = masterShortId ?: deviceShortId,
                        fingerprintSha256 = masterFpHex ?: deviceFpHex,
                        artistName = artistName,
                    )
                }
                status = KeyTrustStatus.TRUSTED_EXACT
            }
        }

        return KeyTrustEvaluation(
            status = status,
            shortId = masterShortId ?: deviceShortId,
            fingerprintSha256 = masterFpHex ?: deviceFpHex,
            artistName = artistName,
            rotatedFromShortId = rotatedFrom,
        )
    }

    private fun inspectAndConvertReceipt(
        bytes: ByteArray,
        expectedDigest32: ByteArray,
        expectedDigestHex: String,
    ): TimestampReceiptInfo {
        val r = native.inspectReceipt(bytes, expectedDigest32)
        val kindName = when (r.kind) {
            EsquisseEngine.RECEIPT_RFC3161 -> "rfc3161"
            EsquisseEngine.RECEIPT_OPENTIMESTAMPS -> "opentimestamps"
            else -> "unknown"
        }
        val valid = r.rc == EsquisseConstants.ES_OK && r.status == EsquisseEngine.RECEIPT_STATUS_VALID
        val reason = if (valid) {
            ""
        } else {
            when (r.status) {
                EsquisseEngine.RECEIPT_STATUS_DIGEST_MISMATCH -> "Empreinte du reçu différente"
                EsquisseEngine.RECEIPT_STATUS_UNSUPPORTED_ALGORITHM -> "Algorithme non supporté"
                EsquisseEngine.RECEIPT_STATUS_UNSUPPORTED_VERSION -> "Version non supportée"
                EsquisseEngine.RECEIPT_STATUS_UNKNOWN_FORMAT -> "Format de reçu inconnu"
                else -> "Reçu malformé (statut=${r.status})"
            }
        }
        return TimestampReceiptInfo(
            kind = kindName,
            valid = valid,
            digestHex = expectedDigestHex,
            genTimeUtc = r.genTimeUtc,
            reason = reason,
        )
    }

    private fun runLevel2Replay(
        bundle: ExtractedProofBundle,
        renderMap: Map<String, Any?>?,
        journalMap: Map<String, Any?>?,
        statsMap: Map<String, Any?>?,
        expPhash: ULong?,
        expDhash: ULong?,
        referencePngPath: String?,
    ): Pair<ProvenanceVerdict, String?> {
        val journalBytes = bundle.journalBytes ?: return ProvenanceVerdict.INVALID_FORMAT to "journal.bin absent"
        val tempDir = createTempReplayDir()
        return try {
            val journalDest = File(tempDir, ProofArchiveBuilder.ENTRY_JOURNAL)
            journalDest.writeBytes(journalBytes)

            val rootCanonical = tempDir.canonicalFile
            for ((relPath, bytes) in bundle.replayAssets) {
                if (!ProofArchiveBuilder.isSafeZipPath(relPath)) {
                    return ProvenanceVerdict.INVALID_FORMAT to "Chemin d'actif non sûr : $relPath"
                }
                val dst = File(tempDir, relPath).canonicalFile
                if (!dst.path.startsWith(rootCanonical.path + File.separator)) {
                    return ProvenanceVerdict.INVALID_FORMAT to "Échappement de dossier refusé : $relPath"
                }
                dst.parentFile?.mkdirs()
                dst.writeBytes(bytes)
            }

            val withPaper = (renderMap?.get("with_paper") as? Boolean) ?: true
            val tintStr = (renderMap?.get("paper_tint_argb") as? String)?.removePrefix("#")
            val paperTint = tintStr?.toLongOrNull(16)?.toInt() ?: 0xFFF7F4EE.toInt()
            val paperGrain = ((renderMap?.get("paper_grain_milli") as? Number)?.toFloat() ?: 30f) / 1000f
            val expChainHead = (journalMap?.get("chain_head_sha256") as? String)?.let {
                EcDsaEncoding.hexDecodeOrNull(it)
            }?.takeIf { it.size == 32 }
            val expPx = (renderMap?.get("canonical_pixels_sha256") as? String)?.let {
                EcDsaEncoding.hexDecodeOrNull(it)
            }?.takeIf { it.size == 32 }

            val req = ReplayVerifyRequest(
                journalPath = journalDest.absolutePath,
                assetsDir = tempDir.absolutePath,
                tempWorkDir = tempDir.absolutePath,
                canvasW = (renderMap?.get("canvas_width") as? Number)?.toInt() ?: 0,
                canvasH = (renderMap?.get("canvas_height") as? Number)?.toInt() ?: 0,
                withPaper = withPaper,
                paperTintArgb = paperTint,
                paperGrain = paperGrain,
                expectedChainHeadSha256 = expChainHead,
                expectedPixelsSha256 = expPx,
                expectedPhash64 = expPhash,
                expectedDhash64 = expDhash,
                expectedStrokeCount = (statsMap?.get("stroke_count") as? Number)?.toLong(),
                expectedTotalSampleCount = (statsMap?.get("total_sample_count") as? Number)?.toLong(),
                expectedLastSeq = (journalMap?.get("last_seq") as? Number)?.toLong(),
                referencePngPath = referencePngPath,
            )
            val res = native.replayVerify(req)
            if (res.rc != EsquisseConstants.ES_OK) {
                return ProvenanceVerdict.TAMPERED_CONTENT to "Rejeu impossible (code=${res.rc})"
            }
            when (res.verdict) {
                EsquisseEngine.REPLAY_VERIFIED_FULL -> ProvenanceVerdict.VERIFIED_FULL to null
                EsquisseEngine.REPLAY_VERIFIED_TOLERANCE -> ProvenanceVerdict.VERIFIED_REPLAY_ROUNDING_TOLERANCE to null
                EsquisseEngine.REPLAY_ERR_CHAIN_MISMATCH -> ProvenanceVerdict.TAMPERED_CONTENT to "Chaîne SHA-256 du journal altérée"
                EsquisseEngine.REPLAY_ERR_STATS_MISMATCH -> ProvenanceVerdict.TAMPERED_CONTENT to "Compteurs du journal incohérents"
                EsquisseEngine.REPLAY_ERR_PIXELS_MISMATCH -> ProvenanceVerdict.TAMPERED_CONTENT to "Pixels rejoués différents"
                else -> ProvenanceVerdict.TAMPERED_CONTENT to "Journal invalide (${res.verdict})"
            }
        } finally {
            tempDir.deleteRecursively()
        }
    }

    private fun createTempReplayDir(): File {
        val base = tempRootDir ?: File(System.getProperty("java.io.tmpdir") ?: "/tmp")
        base.mkdirs()
        return java.nio.file.Files.createTempDirectory(base.toPath(), "esq_replay_").toFile()
    }

    private data class ExtractedProofBundle(
        val envelopeJson: String,
        val journalBytes: ByteArray?,
        val replayAssets: Map<String, ByteArray>,
        val timestamps: Map<String, ByteArray>,
    )

    private fun readProofZipSafely(zipBytes: ByteArray): ExtractedProofBundle? {
        var envelopeJson: String? = null
        var journalBytes: ByteArray? = null
        val replayAssets = LinkedHashMap<String, ByteArray>()
        val timestamps = LinkedHashMap<String, ByteArray>()
        val seen = HashSet<String>()
        var totalBytes = 0L
        var entryCount = 0

        return runCatching {
            ZipInputStream(ByteArrayInputStream(zipBytes)).use { zis ->
                while (true) {
                    val entry = zis.nextEntry ?: break
                    entryCount++
                    require(entryCount <= MAX_ZIP_ENTRIES) { "Trop d'entrées ZIP" }
                    val name = entry.name
                    if (entry.isDirectory) {
                        val trimmed = name.removeSuffix("/")
                        require(trimmed.isEmpty() || ProofArchiveBuilder.isSafeZipPath(trimmed)) {
                            "Chemin ZIP interdit : $name"
                        }
                        continue
                    }
                    require(ProofArchiveBuilder.isSafeZipPath(name)) { "Chemin ZIP interdit : $name" }
                    require(seen.add(name)) { "Entrée ZIP en double : $name" }
                    val data = readZipEntryBounded(zis)
                    totalBytes += data.size.toLong()
                    require(totalBytes <= MAX_ZIP_TOTAL_BYTES) { "Archive .esqproof trop volumineuse" }

                    when {
                        name == ProofArchiveBuilder.ENTRY_ENVELOPE -> envelopeJson = data.toString(Charsets.UTF_8)
                        name == ProofArchiveBuilder.ENTRY_JOURNAL -> journalBytes = data
                        name.startsWith(ProofArchiveBuilder.DIR_TIMESTAMPS) -> {
                            timestamps[name.removePrefix(ProofArchiveBuilder.DIR_TIMESTAMPS)] = data
                        }
                        name.startsWith(ProofArchiveBuilder.DIR_ASSETS) ||
                            name.startsWith("imports/") ||
                            name.startsWith("fonts/") ||
                            name.startsWith("tips/") -> {
                            replayAssets[name] = data
                        }
                    }
                    zis.closeEntry()
                }
            }
            val env = envelopeJson ?: return null
            ExtractedProofBundle(env, journalBytes, replayAssets, timestamps)
        }.getOrNull()
    }

    private fun readZipEntryBounded(zis: ZipInputStream): ByteArray {
        val out = ByteArrayOutputStream()
        val buf = ByteArray(16 * 1024)
        var total = 0L
        while (true) {
            val n = zis.read(buf)
            if (n < 0) break
            total += n
            require(total <= MAX_ZIP_ENTRY_BYTES) { "Entrée ZIP trop volumineuse" }
            out.write(buf, 0, n)
        }
        return out.toByteArray()
    }

    private fun readHeaderBytes(file: File, maxLen: Int): ByteArray =
        runCatching {
            file.inputStream().use { input ->
                val buf = ByteArray(maxLen)
                val n = input.read(buf)
                if (n <= 0) ByteArray(0) else buf.copyOf(n)
            }
        }.getOrDefault(ByteArray(0))

    private fun isLikelyJsonFile(file: File): Boolean {
        val head = readHeaderBytes(file, 64)
        for (b in head) {
            val ch = b.toInt().toChar()
            if (!ch.isWhitespace()) return ch == '{'
        }
        return false
    }

    private fun computeProofDigestBytes(manifestBytes: ByteArray, sigRaw64: ByteArray): ByteArray {
        val md = java.security.MessageDigest.getInstance("SHA-256")
        md.update(manifestBytes)
        md.update(sigRaw64)
        return md.digest()
    }

    companion object {
        private const val MAX_ZIP_ENTRIES = 4096
        private const val MAX_ZIP_ENTRY_BYTES = 64L * 1024L * 1024L
        private const val MAX_ZIP_TOTAL_BYTES = 128L * 1024L * 1024L
        private const val MAX_JSON_BYTES = 16L * 1024L * 1024L
    }
}
