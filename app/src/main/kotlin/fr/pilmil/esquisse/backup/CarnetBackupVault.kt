package fr.pilmil.esquisse.backup

import fr.pilmil.core.platform.backup.AndroidBackupVault
import fr.pilmil.core.platform.backup.BackupException
import fr.pilmil.core.platform.backup.BackupVault
import fr.pilmil.core.platform.backup.CorruptedBackupException
import fr.pilmil.core.platform.backup.InvalidPassphraseException
import fr.pilmil.esquisse.color.UserPalette
import fr.pilmil.esquisse.color.UserPalettesStore
import fr.pilmil.esquisse.library.CarnetEntry
import fr.pilmil.esquisse.library.CarnetMeta
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.SimpleJson
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.Base64
import java.util.UUID

/**
 * Erreurs typées de sauvegarde et restauration de coffre `.pilmil`.
 */
sealed class CarnetBackupException(
    message: String,
    cause: Throwable? = null,
) : Exception(message, cause) {
    class CarnetOpenOnCanvasException(
        message: String = "Le carnet est actuellement ouvert sur la toile",
    ) : CarnetBackupException(message)

    class TooLargeException(
        val actualBytes: Long,
        val maxBytes: Long,
        message: String = "Le carnet dépasse la limite de sauvegarde (.pilmil)",
    ) : CarnetBackupException(message)

    class InvalidPassphraseFormatException(
        message: String = "La phrase secrète doit contenir au moins 8 caractères",
    ) : CarnetBackupException(message)

    class WrongPassphraseException(
        cause: Throwable? = null,
    ) : CarnetBackupException("Phrase secrète incorrecte ou fichier altéré", cause)

    class CorruptedArchiveException(
        message: String,
        cause: Throwable? = null,
    ) : CarnetBackupException(message, cause)

    class IoFailureException(
        message: String,
        cause: Throwable? = null,
    ) : CarnetBackupException(message, cause)
}

/**
 * Liste blanche des chemins autorisés dans un coffre de carnet Esquisse.
 */
object CarnetArchivePaths {
    val KNOWN_FEUILLET_FILES: Set<String> = setOf(
        "meta.json",
        "thumb.png",
        "state.bin",
        "tiles.pack",
        "journal.bin",
        "undo.pack",
        "flat-swatches.json",
        *fr.pilmil.esquisse.reference.ReferenceBoard.FILES.toTypedArray(),
        "export-regions.json",
        "visibility-compositions.json",
        "variant-board.json",
    )
    val KNOWN_CARNET_FILES: Set<String> = setOf("export-recipes.json")
    private const val SELECTIONS_DIR = "named-selections"
    /** Nom écrit par `Uri.encode` suivi de `.sel`. */
    private val SELECTION_FILE_REGEX = Regex("^[A-Za-z0-9_.!~'()*%-]{1,251}\\.sel$")
    const val ASSETS_DIR: String = "assets"
    const val PROOF_RECEIPTS_DIR: String = "proof_receipts"
    private val FEUILLET_ID_REGEX = Regex("^[A-Za-z0-9][A-Za-z0-9_-]{0,127}$")
    private val FORBIDDEN_RECEIPT_EXTENSIONS = setOf("p12", "pfx", "jks", "keystore", "pem", "key")

    /**
     * Valide un chemin relatif `<feuillet>/<fichier relatif>` (ou un fichier connu du carnet) issu d'une archive.
     * Rejette `..`, `.`, chemins absolus, séparateurs Windows, fichiers cachés/temporaires
     * et tout fichier hors liste connue.
     */
    fun isValidRelativePath(rawPath: String): Boolean {
        if (rawPath.isBlank()) return false
        if (rawPath.startsWith("/") || rawPath.startsWith("\\")) return false
        if (rawPath.contains('\\') || rawPath.contains('\u0000')) return false
        if (rawPath.length >= 2 && rawPath[1] == ':') return false

        if (rawPath in KNOWN_CARNET_FILES) return true
        val segments = rawPath.split('/')
        if (segments.size < 2) return false
        // Une sélection peut porter un nom qui commence par un point.
        val selection = segments.size == 3 && segments[1] == SELECTIONS_DIR && SELECTION_FILE_REGEX.matches(segments[2])
        for ((index, segment) in segments.withIndex()) {
            if (segment.isEmpty() || segment == "." || segment == "..") return false
            if (segment.startsWith(".") && !(selection && index == 2)) return false
        }
        val last = segments.last()
        if (last.endsWith(".tmp")) return false

        val feuilletId = segments[0]
        if (!FEUILLET_ID_REGEX.matches(feuilletId)) return false

        return if (segments.size == 2) {
            segments[1] in KNOWN_FEUILLET_FILES
        } else if (segments[1] == ASSETS_DIR) {
            true
        } else if (segments[1] == PROOF_RECEIPTS_DIR) {
            val ext = last.substringAfterLast('.', "").lowercase()
            ext !in FORBIDDEN_RECEIPT_EXTENSIONS
        } else {
            selection
        }
    }
}

/**
 * Sauvegarde et restauration d'un carnet Esquisse complet dans un coffre `.pilmil` v1.
 *
 * Charge utile UTF-8 chiffrée :
 * `{"format":"esquisse-carnet","version":1,"carnet":{meta},"files":[{"path":"<feuillet>/<fichier relatif>","data":"<base64>"}]}`
 */
class CarnetBackupVault(
    private val repository: LibraryRepository,
    private val vault: BackupVault = AndroidBackupVault(),
    private val clockMs: () -> Long = { System.currentTimeMillis() },
) {
    private val paletteFile = File(repository.carnetsRoot.parentFile, "palettes.json")

    /**
     * Calcule la taille totale en octets des fichiers connus d'un carnet sur disque.
     */
    fun measureCarnetBytes(carnetDir: File): Long {
        if (!carnetDir.isDirectory) return 0L
        return collectExportableFiles(carnetDir).sumOf { it.file.length() } + paletteFile.length()
    }

    /**
     * Chiffre le carnet [carnetDir] dans un conteneur `.pilmil`.
     * Efface systématiquement le tableau [passphrase] après usage.
     */
    fun exportCarnetToBytes(
        carnetDir: File,
        passphrase: CharArray,
        isCarnetOpenOnCanvas: Boolean = false,
    ): ByteArray {
        try {
            if (isCarnetOpenOnCanvas) {
                throw CarnetBackupException.CarnetOpenOnCanvasException()
            }
            if (passphrase.size < MIN_PASSPHRASE_LENGTH) {
                throw CarnetBackupException.InvalidPassphraseFormatException()
            }
            if (!carnetDir.isDirectory) {
                throw CarnetBackupException.CorruptedArchiveException("Dossier de carnet introuvable")
            }

            val filesToArchive = collectExportableFiles(carnetDir)
            val totalRawBytes = filesToArchive.sumOf { it.file.length() } + paletteFile.length()
            if (totalRawBytes > MAX_RAW_CARNET_BYTES) {
                throw CarnetBackupException.TooLargeException(
                    actualBytes = totalRawBytes,
                    maxBytes = MAX_RAW_CARNET_BYTES,
                )
            }

            val payloadJson = buildPayloadJson(carnetDir, filesToArchive)
            val payloadSize = payloadJson.toByteArray(Charsets.UTF_8).size.toLong()
            if (payloadSize > MAX_PAYLOAD_UTF8_BYTES) {
                throw CarnetBackupException.TooLargeException(
                    actualBytes = totalRawBytes,
                    maxBytes = MAX_RAW_CARNET_BYTES,
                )
            }

            return try {
                vault.encrypt(payloadJson, passphrase)
            } catch (e: BackupException) {
                throw CarnetBackupException.IoFailureException("Chiffrement impossible", e)
            }
        } finally {
            passphrase.fill('\u0000')
        }
    }

    /**
     * Chiffre le carnet et écrit le conteneur complet vers [output] sans aucune écriture
     * partielle en cas de dépassement de taille ou d'erreur.
     */
    fun exportCarnetToStream(
        carnetDir: File,
        passphrase: CharArray,
        output: OutputStream,
        isCarnetOpenOnCanvas: Boolean = false,
    ) {
        val container = exportCarnetToBytes(
            carnetDir = carnetDir,
            passphrase = passphrase,
            isCarnetOpenOnCanvas = isCarnetOpenOnCanvas,
        )
        try {
            output.write(container)
            output.flush()
        } catch (e: IOException) {
            throw CarnetBackupException.IoFailureException("Écriture du fichier impossible", e)
        }
    }

    /**
     * Restaure un conteneur `.pilmil` dans un **nouveau** carnet (jamais d'écrasement).
     * Efface systématiquement le tableau [passphrase] après usage.
     */
    fun restoreCarnetFromBytes(
        container: ByteArray,
        passphrase: CharArray,
        restoredSuffix: String = DEFAULT_RESTORED_SUFFIX,
    ): CarnetEntry {
        try {
            if (passphrase.isEmpty()) {
                throw CarnetBackupException.WrongPassphraseException()
            }
            if (container.size > MAX_CONTAINER_BYTES) {
                throw CarnetBackupException.TooLargeException(
                    actualBytes = container.size.toLong(),
                    maxBytes = MAX_CONTAINER_BYTES.toLong(),
                )
            }

            val payloadJson = decryptContainer(container, passphrase)
            val parsed = parseAndValidatePayload(payloadJson)
            return materializeRestoredCarnet(parsed, restoredSuffix)
        } finally {
            passphrase.fill('\u0000')
        }
    }

    /**
     * Lit un flux `.pilmil` borné en taille puis restaure le carnet dans un nouveau dossier.
     */
    fun restoreCarnetFromStream(
        input: InputStream,
        passphrase: CharArray,
        restoredSuffix: String = DEFAULT_RESTORED_SUFFIX,
    ): CarnetEntry {
        val container = try {
            readBoundedBytes(input, MAX_CONTAINER_BYTES)
        } catch (e: CarnetBackupException) {
            passphrase.fill('\u0000')
            throw e
        } catch (e: IOException) {
            passphrase.fill('\u0000')
            throw CarnetBackupException.IoFailureException("Lecture du fichier impossible", e)
        }
        return restoreCarnetFromBytes(container, passphrase, restoredSuffix)
    }

    private fun decryptContainer(container: ByteArray, passphrase: CharArray): String {
        return try {
            vault.decrypt(container, passphrase)
        } catch (e: InvalidPassphraseException) {
            throw CarnetBackupException.WrongPassphraseException(e)
        } catch (e: CorruptedBackupException) {
            if (e.message?.contains("supérieure à", ignoreCase = true) == true) {
                throw CarnetBackupException.TooLargeException(
                    actualBytes = MAX_PAYLOAD_UTF8_BYTES.toLong() + 1L,
                    maxBytes = MAX_PAYLOAD_UTF8_BYTES.toLong(),
                    message = e.message ?: "Archive trop volumineuse",
                )
            }
            throw CarnetBackupException.CorruptedArchiveException(
                e.message ?: "Fichier .pilmil corrompu",
                e,
            )
        } catch (e: BackupException) {
            throw CarnetBackupException.CorruptedArchiveException(
                e.message ?: "Déchiffrement impossible",
                e,
            )
        }
    }

    private fun buildPayloadJson(
        carnetDir: File,
        filesToArchive: List<ArchivedSourceFile>,
    ): String {
        val meta = repository.readCarnetMeta(carnetDir)
        val carnetMap = linkedMapOf<String, Any?>(
            "id" to meta.id,
            "title" to meta.title,
            "coverColorArgb" to meta.coverColorArgb,
            "createdAtMs" to meta.createdAtMs,
            "updatedAtMs" to meta.updatedAtMs,
        )
        val encoder = Base64.getEncoder()
        val encodedFiles = filesToArchive.map { entry ->
            val raw = try {
                entry.file.readBytes()
            } catch (e: IOException) {
                throw CarnetBackupException.IoFailureException(
                    "Lecture impossible : ${entry.relativePath}",
                    e,
                )
            }
            linkedMapOf<String, Any?>(
                "path" to entry.relativePath,
                "data" to encoder.encodeToString(raw),
            )
        }

        val palettes = try {
            if (paletteFile.isFile) paletteFile.readText().also { UserPalettesStore.decodeBackup(it) } else null
        } catch (e: Exception) {
            throw CarnetBackupException.IoFailureException("Lecture des palettes impossible", e)
        }
        return SimpleJson.formatCompactObject(
            linkedMapOf(
                "format" to FORMAT_ID,
                "version" to FORMAT_VERSION,
                "carnet" to carnetMap,
                "files" to encodedFiles,
                "userPalettes" to palettes,
            ),
        )
    }

    private fun parseAndValidatePayload(payloadJson: String): ParsedPayload {
        val root = SimpleJson.parseObjectOrNull(payloadJson)
            ?: throw CarnetBackupException.CorruptedArchiveException("Contenu JSON invalide")

        val format = root["format"] as? String
        if (format != FORMAT_ID) {
            throw CarnetBackupException.CorruptedArchiveException("Format de coffre inconnu")
        }

        val versionNum = root["version"]
        if (versionNum !is Long && versionNum !is Int) {
            throw CarnetBackupException.CorruptedArchiveException("Version de coffre invalide")
        }
        if ((versionNum as Number).toLong() != FORMAT_VERSION.toLong()) {
            throw CarnetBackupException.CorruptedArchiveException("Version de coffre non prise en charge")
        }

        @Suppress("UNCHECKED_CAST")
        val carnetMap = root["carnet"] as? Map<String, Any?>
            ?: throw CarnetBackupException.CorruptedArchiveException("Métadonnées du carnet absentes")

        val rawFiles = root["files"] as? List<*>
            ?: throw CarnetBackupException.CorruptedArchiveException("Liste des fichiers absente")

        val decoder = Base64.getDecoder()
        val seenPaths = HashSet<String>(rawFiles.size)
        val decodedFiles = ArrayList<DecodedArchiveFile>(rawFiles.size)
        var totalDecodedBytes = 0L

        for (item in rawFiles) {
            @Suppress("UNCHECKED_CAST")
            val obj = item as? Map<String, Any?>
                ?: throw CarnetBackupException.CorruptedArchiveException("Entrée de fichier invalide")
            val relPath = obj["path"] as? String
                ?: throw CarnetBackupException.CorruptedArchiveException("Chemin de fichier manquant")
            if (!CarnetArchivePaths.isValidRelativePath(relPath)) {
                throw CarnetBackupException.CorruptedArchiveException("Chemin non autorisé : $relPath")
            }
            if (!seenPaths.add(relPath)) {
                throw CarnetBackupException.CorruptedArchiveException("Chemin en double : $relPath")
            }
            val dataB64 = obj["data"] as? String
                ?: throw CarnetBackupException.CorruptedArchiveException("Données absentes pour $relPath")
            val bytes = try {
                decoder.decode(dataB64)
            } catch (e: IllegalArgumentException) {
                throw CarnetBackupException.CorruptedArchiveException("Base64 invalide pour $relPath", e)
            }
            totalDecodedBytes += bytes.size.toLong()
            if (totalDecodedBytes > MAX_PAYLOAD_UTF8_BYTES) {
                throw CarnetBackupException.TooLargeException(
                    actualBytes = totalDecodedBytes,
                    maxBytes = MAX_PAYLOAD_UTF8_BYTES.toLong(),
                )
            }
            decodedFiles.add(DecodedArchiveFile(relativePath = relPath, bytes = bytes))
        }

        val originalTitle = (carnetMap["title"] as? String)?.trim()?.takeIf { it.isNotEmpty() }
            ?: LibraryRepository.DEFAULT_CARNET_TITLE
        val coverColor = (carnetMap["coverColorArgb"] as? Number)?.toLong()?.toInt()
            ?: CarnetMeta.DEFAULT_COVER_COLOR
        val createdAtMs = (carnetMap["createdAtMs"] as? Number)?.toLong()?.takeIf { it > 0L }
            ?: clockMs()

        return ParsedPayload(
            originalTitle = originalTitle,
            coverColorArgb = coverColor,
            createdAtMs = createdAtMs,
            files = decodedFiles,
            palettes = root["userPalettes"]?.let {
                try {
                    UserPalettesStore.decodeBackup(requireNotNull(it as? String))
                } catch (e: IllegalArgumentException) {
                    throw CarnetBackupException.CorruptedArchiveException("Palettes invalides", e)
                }
            }.orEmpty(),
        )
    }

    private fun materializeRestoredCarnet(
        parsed: ParsedPayload,
        restoredSuffix: String,
    ): CarnetEntry {
        repository.carnetsRoot.mkdirs()
        val newCarnetId = allocateUniqueCarnetId()
        val stagingDir = File(repository.carnetsRoot, ".restore-${UUID.randomUUID()}")
        val finalDir = File(repository.carnetsRoot, newCarnetId)
        val suffixClean = restoredSuffix.trim().ifEmpty { DEFAULT_RESTORED_SUFFIX }
        val newTitle = "${parsed.originalTitle} ($suffixClean)"
        val now = clockMs()

        try {
            if (!stagingDir.mkdirs()) {
                throw CarnetBackupException.IoFailureException("Création du dossier temporaire impossible")
            }
            val stagingCanonical = stagingDir.canonicalFile.toPath()

            for (file in parsed.files) {
                val target = File(stagingDir, file.relativePath)
                val targetCanonical = target.canonicalFile.toPath()
                if (!targetCanonical.startsWith(stagingCanonical)) {
                    throw CarnetBackupException.CorruptedArchiveException(
                        "Chemin hors périmètre : ${file.relativePath}",
                    )
                }
                LibraryRepository.atomicWriteBytes(target, file.bytes)
            }

            val newMetaContent = SimpleJson.formatObject(
                linkedMapOf(
                    "id" to newCarnetId,
                    "title" to newTitle,
                    "coverColorArgb" to parsed.coverColorArgb,
                    "createdAtMs" to parsed.createdAtMs,
                    "updatedAtMs" to now,
                ),
            )
            LibraryRepository.atomicWriteBytes(
                File(stagingDir, LibraryRepository.META_FILE),
                newMetaContent.toByteArray(Charsets.UTF_8),
            )

            moveDirectory(stagingDir, finalDir)

            val restoredMeta = repository.readCarnetMeta(finalDir)
            val restoredFeuillets = repository.listFeuillets(newCarnetId)
            UserPalettesStore(paletteFile).mergeBackup(parsed.palettes)
            return CarnetEntry(
                meta = restoredMeta,
                dir = finalDir,
                feuillets = restoredFeuillets,
            )
        } catch (e: CarnetBackupException) {
            stagingDir.deleteRecursively()
            throw e
        } catch (e: Exception) {
            stagingDir.deleteRecursively()
            finalDir.deleteRecursively()
            throw CarnetBackupException.IoFailureException("Restauration du carnet impossible", e)
        }
    }

    private fun allocateUniqueCarnetId(): String {
        var candidate: String
        do {
            val short = UUID.randomUUID().toString().substring(0, 8)
            candidate = "carnet-$short"
        } while (File(repository.carnetsRoot, candidate).exists())
        return candidate
    }

    private fun collectExportableFiles(carnetDir: File): List<ArchivedSourceFile> {
        val result = ArrayList<ArchivedSourceFile>()
        val feuilletDirs = carnetDir.listFiles { f -> f.isDirectory && !f.name.startsWith(".") }
            ?.sortedBy { it.name }
            ?: return emptyList()

        for (name in CarnetArchivePaths.KNOWN_CARNET_FILES.sorted()) {
            val f = File(carnetDir, name)
            if (f.isFile) result.add(ArchivedSourceFile(relativePath = name, file = f))
        }
        for (feuilletDir in feuilletDirs) {
            val feuilletId = feuilletDir.name
            // Une image de référence retirée mais pas encore effacée ne part pas dans la sauvegarde.
            val cited = fr.pilmil.esquisse.reference.ReferenceFiles.citedImages(feuilletDir)
            for (knownName in CarnetArchivePaths.KNOWN_FEUILLET_FILES.sorted()) {
                val retired = cited != null && knownName in fr.pilmil.esquisse.reference.ReferenceBoard.FILES &&
                    knownName !in cited
                if (retired) continue
                val f = File(feuilletDir, knownName)
                if (f.isFile) {
                    val rel = "$feuilletId/$knownName"
                    if (CarnetArchivePaths.isValidRelativePath(rel)) {
                        result.add(ArchivedSourceFile(relativePath = rel, file = f))
                    }
                }
            }
            File(feuilletDir, "named-selections").listFiles()?.sortedBy { it.name }?.forEach { f ->
                val rel = "$feuilletId/named-selections/${f.name}"
                if (f.isFile && CarnetArchivePaths.isValidRelativePath(rel)) {
                    result.add(ArchivedSourceFile(relativePath = rel, file = f))
                }
            }
            val assetsDir = File(feuilletDir, CarnetArchivePaths.ASSETS_DIR)
            if (assetsDir.isDirectory) {
                collectSubdirRecursively(feuilletId, CarnetArchivePaths.ASSETS_DIR, assetsDir, assetsDir, result)
            }
            val receiptsDir = File(feuilletDir, CarnetArchivePaths.PROOF_RECEIPTS_DIR)
            if (receiptsDir.isDirectory) {
                collectSubdirRecursively(feuilletId, CarnetArchivePaths.PROOF_RECEIPTS_DIR, receiptsDir, receiptsDir, result)
            }
        }
        return result
    }

    private fun collectSubdirRecursively(
        feuilletId: String,
        subDirName: String,
        rootDir: File,
        current: File,
        out: MutableList<ArchivedSourceFile>,
    ) {
        val children = current.listFiles()?.sortedBy { it.name } ?: return
        for (child in children) {
            if (child.name.startsWith(".") || child.name.endsWith(".tmp")) continue
            if (child.isDirectory) {
                collectSubdirRecursively(feuilletId, subDirName, rootDir, child, out)
            } else if (child.isFile) {
                val relInside = child.relativeTo(rootDir).invariantSeparatorsPath
                val rel = "$feuilletId/$subDirName/$relInside"
                if (CarnetArchivePaths.isValidRelativePath(rel)) {
                    out.add(ArchivedSourceFile(relativePath = rel, file = child))
                }
            }
        }
    }

    private data class ArchivedSourceFile(
        val relativePath: String,
        val file: File,
    )

    private data class DecodedArchiveFile(
        val relativePath: String,
        val bytes: ByteArray,
    )

    private data class ParsedPayload(
        val originalTitle: String,
        val coverColorArgb: Int,
        val createdAtMs: Long,
        val files: List<DecodedArchiveFile>,
        val palettes: List<UserPalette>,
    )

    companion object {
        const val FORMAT_ID: String = "esquisse-carnet"
        const val FORMAT_VERSION: Int = 1
        const val MIN_PASSPHRASE_LENGTH: Int = 8
        const val MAX_RAW_CARNET_BYTES: Long = 35L * 1024L * 1024L
        const val MAX_PAYLOAD_UTF8_BYTES: Int = 50 * 1024 * 1024
        const val MAX_CONTAINER_BYTES: Int = 60 * 1024 * 1024
        const val DEFAULT_RESTORED_SUFFIX: String = "restauré"

        private fun readBoundedBytes(input: InputStream, maxBytes: Int): ByteArray {
            val out = ByteArrayOutputStream()
            val buf = ByteArray(16 * 1024)
            var total = 0L
            while (true) {
                val read = input.read(buf)
                if (read < 0) break
                total += read
                if (total > maxBytes) {
                    throw CarnetBackupException.TooLargeException(
                        actualBytes = total,
                        maxBytes = maxBytes.toLong(),
                    )
                }
                out.write(buf, 0, read)
            }
            return out.toByteArray()
        }

        private fun moveDirectory(src: File, dst: File) {
            try {
                Files.move(src.toPath(), dst.toPath(), StandardCopyOption.ATOMIC_MOVE)
            } catch (_: Exception) {
                try {
                    Files.move(src.toPath(), dst.toPath())
                } catch (_: Exception) {
                    check(src.renameTo(dst)) { "Renommage impossible de ${src.name} vers ${dst.name}" }
                }
            }
        }
    }
}
