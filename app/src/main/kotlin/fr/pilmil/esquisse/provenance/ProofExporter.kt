package fr.pilmil.esquisse.provenance

import fr.pilmil.esquisse.backup.CarnetArchivePaths
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.EsquisseFiles
import fr.pilmil.esquisse.engine.NativeReceiptInspection
import fr.pilmil.esquisse.engine.ProvenanceManifestSigner
import fr.pilmil.esquisse.library.LibraryRepository
import java.io.File
import java.io.IOException
import java.security.MessageDigest
import java.security.SecureRandom
import java.util.Locale

data class ProofBundleExportInput(
    val manifestBytes: ByteArray,
    val envelope: ProvenanceEnvelope,
    val journalFile: File? = null,
    val assetFiles: Map<String, File> = emptyMap(),
    val receiptFiles: Map<String, ByteArray> = emptyMap(),
)

data class ImportedReceiptResult(
    val savedFile: File,
    val entry: ProvenanceTimestampEntry,
    val inspection: NativeReceiptInspection,
)

/**
 * Orchestrateur d'export et d'ancrage hors ligne des preuves d'authenticité :
 * - PNG signé (`esQp` + XMP optionnel) via `es_export_png_with_provenance`
 * - ORA signé (`META-INF/esquisse-proof.json`) via `es_export_ora_with_provenance`
 * - Enveloppe légère `.esqproof.json`
 * - Paquet complet rejouable `.esqproof` (via [ProofArchiveBuilder])
 * - Journal brut `.esqlog`
 * - Requête RFC 3161 `.tsq` et import SAF de reçus `.tsr` / `.ots` dans `proof_receipts/`
 */
class ProofExporter(
    private val signer: ProvenanceSigner,
    private val artistIdentityProvider: () -> ArtistIdentityProof? = { null },
    private val secureRandom: SecureRandom = SecureRandom(),
    private val tsqBuilder: (ByteArray, ByteArray) -> ByteArray? = { digest, nonce ->
        EsquisseFiles.provenanceBuildTsq(digest, nonce)
    },
    private val receiptInspector: (ByteArray, ByteArray) -> NativeReceiptInspection = { bytes, digest ->
        EsquisseFiles.provenanceInspectReceipt(bytes, digest)
    },
) {
    constructor(
        signer: ProvenanceSigner,
        masterKey: AtelierMasterKey?,
        secureRandom: SecureRandom = SecureRandom(),
    ) : this(
        signer = signer,
        artistIdentityProvider = { masterKey?.buildArtistIdentityProof() },
        secureRandom = secureRandom,
    )

    /**
     * Signe `manifestBytes` avec la clé de l'appareil et attache automatiquement `artist_identity`
     * si une Clé d'atelier est configurée.
     */
    fun buildSignedEnvelope(
        manifestBytes: ByteArray,
        attestationChallenge: ByteArray? = null,
        externalTimestamps: List<ProvenanceTimestampEntry> = emptyList(),
    ): ProvenanceEnvelope {
        val base = AndroidKeystoreSigner.buildEnvelope(
            signer = signer,
            manifestBytes = manifestBytes,
            attestationChallenge = attestationChallenge,
            externalTimestamps = externalTimestamps,
        )
        val identityProof = artistIdentityProvider()
        return if (identityProof != null) {
            base.copy(signature = base.signature.copy(artistIdentity = identityProof))
        } else {
            base
        }
    }

    /** Callback prêt pour `es_export_png_with_provenance` / `es_export_ora_with_provenance`. */
    fun createEngineManifestSigner(
        attestationChallenge: ByteArray? = null,
        externalTimestamps: List<ProvenanceTimestampEntry> = emptyList(),
    ): ProvenanceManifestSigner = ProvenanceManifestSigner { manifestBytes ->
        runCatching {
            buildSignedEnvelope(
                manifestBytes = manifestBytes,
                attestationChallenge = attestationChallenge,
                externalTimestamps = externalTimestamps,
            ).toJson(pretty = false).toByteArray(Charsets.UTF_8)
        }.getOrNull()
    }

    fun exportPngWithProvenance(
        engine: EsquisseEngine,
        outFile: File,
        engineVersion: String?,
        platform: String?,
        withPaper: Boolean,
        paperTextureCode: Int,
        embedXmp: Boolean = true,
        sealedUtcEpochS: Long = System.currentTimeMillis() / 1000L,
        attestationChallenge: ByteArray? = null,
    ): Int {
        outFile.parentFile?.mkdirs()
        return engine.exportPngWithProvenance(
            path = outFile.absolutePath,
            engineVersion = engineVersion,
            platform = platform,
            withPaper = withPaper,
            paperTextureCode = paperTextureCode,
            embedXmp = embedXmp,
            sealedUtcEpochS = sealedUtcEpochS,
            signer = createEngineManifestSigner(attestationChallenge = attestationChallenge),
        )
    }

    fun exportOraWithProvenance(
        engine: EsquisseEngine,
        outFile: File,
        engineVersion: String?,
        platform: String?,
        withPaper: Boolean,
        paperTextureCode: Int,
        sealedUtcEpochS: Long = System.currentTimeMillis() / 1000L,
        attestationChallenge: ByteArray? = null,
    ): Int {
        outFile.parentFile?.mkdirs()
        return engine.exportOraWithProvenance(
            path = outFile.absolutePath,
            engineVersion = engineVersion,
            platform = platform,
            withPaper = withPaper,
            paperTextureCode = paperTextureCode,
            sealedUtcEpochS = sealedUtcEpochS,
            signer = createEngineManifestSigner(attestationChallenge = attestationChallenge),
        )
    }

    fun exportLightweightProofJson(
        outFile: File,
        envelope: ProvenanceEnvelope,
        pretty: Boolean = true,
    ) {
        LibraryRepository.atomicWriteBytes(
            outFile,
            envelope.toJson(pretty = pretty).toByteArray(Charsets.UTF_8),
        )
    }

    fun exportProofBundle(
        outFile: File,
        input: ProofBundleExportInput,
        feuilletDir: File? = null,
    ) {
        val collectedReceipts = LinkedHashMap<String, ByteArray>()
        collectedReceipts.putAll(input.receiptFiles)
        val mergedTimestamps = input.envelope.externalTimestamps.toMutableList()

        if (feuilletDir != null) {
            val digestBytes = EcDsaEncoding.hexDecodeOrNull(input.envelope.proofDigestSha256)
            val receiptsDir = File(feuilletDir, CarnetArchivePaths.PROOF_RECEIPTS_DIR)
            if (receiptsDir.isDirectory && digestBytes != null && digestBytes.size == 32) {
                receiptsDir.listFiles()?.sortedBy { it.name }?.forEach { file ->
                    if (!file.isFile || file.length() > MAX_RECEIPT_BYTES) return@forEach
                    val ext = file.extension.lowercase(Locale.ROOT)
                    if (ext != "tsr" && ext != "ots") return@forEach
                    val bytes = runCatching { file.readBytes() }.getOrNull() ?: return@forEach
                    val insp = receiptInspector(bytes, digestBytes)
                    if (insp.rc == EsquisseConstants.ES_OK &&
                        insp.status == EsquisseEngine.RECEIPT_STATUS_VALID
                    ) {
                        collectedReceipts.putIfAbsent(file.name, bytes)
                        val b64 = EcDsaEncoding.base64UrlEncode(bytes)
                        if (mergedTimestamps.none { it.receiptB64 == b64 }) {
                            mergedTimestamps += ProvenanceTimestampEntry(
                                kind = receiptKindName(insp.kind),
                                receiptB64 = b64,
                                declaredGenTimeUtc = insp.genTimeUtc,
                            )
                        }
                    }
                }
            }
        }

        val finalEnvelope = if (mergedTimestamps != input.envelope.externalTimestamps) {
            input.envelope.copy(externalTimestamps = mergedTimestamps)
        } else {
            input.envelope
        }

        ProofArchiveBuilder.writeBundle(
            outFile = outFile,
            envelope = finalEnvelope,
            manifestBytes = input.manifestBytes,
            journalFile = input.journalFile,
            assetFiles = input.assetFiles,
            receiptFiles = collectedReceipts,
        )
    }

    /**
     * Exporte le fichier `journal.bin` brut (`.esqlog`) d'un feuillet pour rejeu Niveau 2.
     */
    fun exportRawJournal(feuilletDir: File, outFile: File) {
        val journalFile = File(feuilletDir, JOURNAL_FILE)
        if (!journalFile.isFile) {
            throw IOException("Journal introuvable : ${journalFile.absolutePath}")
        }
        outFile.parentFile?.mkdirs()
        journalFile.inputStream().buffered().use { input ->
            outFile.outputStream().buffered().use { output ->
                input.copyTo(output)
            }
        }
    }

    /**
     * Construit et écrit une requête RFC 3161 (`.tsq`) pour `proofDigestSha256Hex`.
     */
    fun buildTsqBytes(proofDigestSha256Hex: String): ByteArray {
        val digest = EcDsaEncoding.hexDecodeOrNull(proofDigestSha256Hex.trim())
            ?: throw IllegalArgumentException("Empreinte proof_digest_sha256 invalide")
        require(digest.size == 32) { "Empreinte SHA-256 de 32 octets attendue" }
        val nonce = ByteArray(8)
        secureRandom.nextBytes(nonce)
        return tsqBuilder(digest, nonce)
            ?: throw IOException("Génération de la requête .tsq impossible")
    }

    fun exportTsq(proofDigestSha256Hex: String, outFile: File): ByteArray {
        val tsq = buildTsqBytes(proofDigestSha256Hex)
        LibraryRepository.atomicWriteBytes(outFile, tsq)
        return tsq
    }

    /**
     * Valide un reçu `.tsr` ou `.ots` importé via SAF vis-à-vis de `expectedProofDigestHex`
     * via `es_provenance_inspect_receipt`, puis l'enregistre dans `feuilletDir/proof_receipts/`.
     */
    fun importTimestampReceipt(
        feuilletDir: File,
        fileName: String,
        receiptBytes: ByteArray,
        expectedProofDigestHex: String,
    ): Result<ImportedReceiptResult> = runCatching {
        val cleanName = sanitizeReceiptFileName(fileName)
        val digest = EcDsaEncoding.hexDecodeOrNull(expectedProofDigestHex.trim())
            ?: throw IllegalArgumentException("Empreinte proof_digest_sha256 invalide")
        require(digest.size == 32) { "Empreinte SHA-256 de 32 octets attendue" }

        val inspection = receiptInspector(receiptBytes, digest)
        require(
            inspection.rc == EsquisseConstants.ES_OK &&
                inspection.status == EsquisseEngine.RECEIPT_STATUS_VALID,
        ) {
            "Reçu d'horodatage invalide (code=${inspection.rc}, statut=${inspection.status})"
        }

        val receiptsDir = File(feuilletDir, CarnetArchivePaths.PROOF_RECEIPTS_DIR).apply { mkdirs() }
        val dest = File(receiptsDir, cleanName)
        LibraryRepository.atomicWriteBytes(dest, receiptBytes)

        val entry = ProvenanceTimestampEntry(
            kind = receiptKindName(inspection.kind),
            receiptB64 = EcDsaEncoding.base64UrlEncode(receiptBytes),
            declaredGenTimeUtc = inspection.genTimeUtc,
        )
        ImportedReceiptResult(savedFile = dest, entry = entry, inspection = inspection)
    }

    private fun sanitizeReceiptFileName(rawName: String): String {
        val trimmed = rawName.trim()
        require(
            trimmed.isNotEmpty() &&
                !trimmed.contains('/') &&
                !trimmed.contains('\\') &&
                !trimmed.contains('\u0000') &&
                !trimmed.contains("..") &&
                trimmed != "." &&
                !trimmed.startsWith('.'),
        ) {
            "Nom de reçu interdit : $rawName"
        }
        val ext = trimmed.substringAfterLast('.', "").lowercase(Locale.ROOT)
        require(ext == "tsr" || ext == "ots") {
            "Extension de reçu non prise en charge (attendu .tsr ou .ots) : $trimmed"
        }
        return trimmed.replace(Regex("[^A-Za-z0-9._-]"), "_")
    }

    private fun receiptKindName(kind: Int): String = when (kind) {
        EsquisseEngine.RECEIPT_RFC3161 -> "rfc3161"
        EsquisseEngine.RECEIPT_OPENTIMESTAMPS -> "opentimestamps"
        else -> "unknown"
    }

    companion object {
        const val JOURNAL_FILE = "journal.bin"
        private const val MAX_RECEIPT_BYTES = 1024L * 1024L

        fun sha256File(file: File): ByteArray {
            val md = MessageDigest.getInstance("SHA-256")
            val buf = ByteArray(16 * 1024)
            file.inputStream().buffered().use { input ->
                while (true) {
                    val n = input.read(buf)
                    if (n < 0) break
                    md.update(buf, 0, n)
                }
            }
            return md.digest()
        }

        fun computeCanonicalPixelsSha256(
            pixels: ByteArray,
            width: Int,
            height: Int,
            channels: Int,
        ): ByteArray {
            require(width > 0 && height > 0 && (channels == 3 || channels == 4))
            require(pixels.size >= width * height * channels)
            val md = MessageDigest.getInstance("SHA-256")
            md.update(ProvenanceDomains.PIXELS)
            md.update(le32(width))
            md.update(le32(height))
            md.update(byteArrayOf(channels.toByte()))
            md.update(pixels, 0, width * height * channels)
            return md.digest()
        }

        private fun le32(v: Int): ByteArray = byteArrayOf(
            (v and 0xff).toByte(),
            ((v ushr 8) and 0xff).toByte(),
            ((v ushr 16) and 0xff).toByte(),
            ((v ushr 24) and 0xff).toByte(),
        )
    }
}
