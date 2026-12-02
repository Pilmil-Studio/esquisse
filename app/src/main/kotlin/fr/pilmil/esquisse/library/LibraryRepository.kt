package fr.pilmil.esquisse.library

import java.io.File
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.UUID

/**
 * Gestionnaire local des carnets et feuillets dans `<root>/carnets/<carnet>/<feuillet>/`.
 * Chaque carnet et chaque feuillet dispose d'un `meta.json` écrit atomiquement et tolérant
 * aux fichiers manquants ou corrompus.
 */
class LibraryRepository(
    filesDir: File,
    private val clockMs: () -> Long = { System.currentTimeMillis() },
) {
    val carnetsRoot: File = File(filesDir, CARNETS_DIR)

    init {
        carnetsRoot.mkdirs()
    }

    fun listCarnets(): List<CarnetEntry> {
        if (!carnetsRoot.isDirectory) return emptyList()
        val dirs = carnetsRoot.listFiles { f -> f.isDirectory && !f.name.startsWith(".") }
            ?: return emptyList()
        return dirs.map { carnetDir ->
            val meta = readCarnetMeta(carnetDir)
            val feuillets = listFeuillets(carnetDir)
            CarnetEntry(meta = meta, dir = carnetDir, feuillets = feuillets)
        }.sortedByDescending { it.meta.updatedAtMs }
    }

    fun listFeuillets(carnetId: String): List<FeuilletEntry> {
        val carnetDir = File(carnetsRoot, carnetId)
        if (!carnetDir.isDirectory) return emptyList()
        return listFeuillets(carnetDir)
    }

    private fun listFeuillets(carnetDir: File): List<FeuilletEntry> {
        val dirs = carnetDir.listFiles { f -> f.isDirectory && !f.name.startsWith(".") }
            ?: return emptyList()
        return dirs.map { feuilletDir ->
            val meta = readFeuilletMeta(feuilletDir)
            FeuilletEntry(
                carnetId = carnetDir.name,
                meta = meta,
                dir = feuilletDir,
                thumbFile = File(feuilletDir, THUMB_FILE),
            )
        }.sortedByDescending { it.meta.updatedAtMs }
    }

    fun findFeuillet(carnetId: String, feuilletId: String): FeuilletEntry? {
        if (carnetId.isBlank() || feuilletId.isBlank()) return null
        val carnetDir = File(carnetsRoot, carnetId)
        val feuilletDir = File(carnetDir, feuilletId)
        if (!feuilletDir.isDirectory) return null
        return FeuilletEntry(
            carnetId = carnetId,
            meta = readFeuilletMeta(feuilletDir),
            dir = feuilletDir,
            thumbFile = File(feuilletDir, THUMB_FILE),
        )
    }

    fun createCarnet(
        title: String,
        coverColorArgb: Int = CarnetMeta.DEFAULT_COVER_COLOR,
    ): CarnetEntry {
        carnetsRoot.mkdirs()
        val id = uniqueId("carnet", carnetsRoot)
        val dir = File(carnetsRoot, id).apply { mkdirs() }
        val now = clockMs()
        val meta = CarnetMeta(
            id = id,
            title = title.trim().ifEmpty { DEFAULT_CARNET_TITLE },
            coverColorArgb = coverColorArgb,
            createdAtMs = now,
            updatedAtMs = now,
        )
        writeCarnetMeta(dir, meta)
        return CarnetEntry(meta = meta, dir = dir, feuillets = emptyList())
    }

    fun renameCarnet(carnetId: String, newTitle: String): CarnetMeta? {
        val dir = File(carnetsRoot, carnetId)
        if (!dir.isDirectory) return null
        val trimmed = newTitle.trim()
        if (trimmed.isEmpty()) return readCarnetMeta(dir)
        val current = readCarnetMeta(dir)
        val updated = current.copy(title = trimmed, updatedAtMs = clockMs())
        writeCarnetMeta(dir, updated)
        return updated
    }

    fun duplicateCarnet(carnetId: String, copySuffix: String = "copie"): CarnetEntry? {
        val srcDir = File(carnetsRoot, carnetId)
        if (!srcDir.isDirectory) return null
        val srcMeta = readCarnetMeta(srcDir)
        val newId = uniqueId("carnet", carnetsRoot)
        val dstDir = File(carnetsRoot, newId)
        copyDirectoryRecursively(srcDir, dstDir)

        val now = clockMs()
        val newMeta = srcMeta.copy(
            id = newId,
            title = "${srcMeta.title} ($copySuffix)",
            createdAtMs = now,
            updatedAtMs = now,
        )
        writeCarnetMeta(dstDir, newMeta)
        val feuillets = listFeuillets(dstDir).map { entry ->
            val updatedSheet = entry.meta.copy(createdAtMs = now, updatedAtMs = now)
            writeFeuilletMeta(entry.dir, updatedSheet)
            entry.copy(carnetId = newId, meta = updatedSheet)
        }
        return CarnetEntry(meta = newMeta, dir = dstDir, feuillets = feuillets)
    }

    fun deleteCarnet(carnetId: String): Boolean {
        val dir = File(carnetsRoot, carnetId)
        if (!dir.isDirectory) return false
        return dir.deleteRecursively()
    }

    fun createFeuillet(
        carnetId: String,
        title: String,
        paperColorArgb: Int = PaperTint.DEFAULT.argb,
        gridType: GridType = GridType.NONE,
        widthPx: Int = 0,
        heightPx: Int = 0,
    ): FeuilletEntry? {
        val carnetDir = File(carnetsRoot, carnetId)
        if (!carnetDir.isDirectory) return null
        val id = uniqueId("feuillet", carnetDir)
        val dir = File(carnetDir, id).apply { mkdirs() }
        val now = clockMs()
        val safePaper = if ((paperColorArgb and 0x00FFFFFF) == 0x00FFFFFF) {
            PaperTint.DEFAULT.argb
        } else {
            paperColorArgb
        }
        val meta = FeuilletMeta(
            id = id,
            title = title.trim().ifEmpty { DEFAULT_FEUILLET_TITLE },
            paperColorArgb = safePaper,
            gridType = gridType,
            widthPx = widthPx.coerceAtLeast(0),
            heightPx = heightPx.coerceAtLeast(0),
            createdAtMs = now,
            updatedAtMs = now,
        )
        writeFeuilletMeta(dir, meta)
        touchCarnet(carnetDir, now)
        return FeuilletEntry(
            carnetId = carnetId,
            meta = meta,
            dir = dir,
            thumbFile = File(dir, THUMB_FILE),
        )
    }

    fun renameFeuillet(carnetId: String, feuilletId: String, newTitle: String): FeuilletMeta? {
        val carnetDir = File(carnetsRoot, carnetId)
        val dir = File(carnetDir, feuilletId)
        if (!dir.isDirectory) return null
        val current = readFeuilletMeta(dir)
        val trimmed = newTitle.trim()
        if (trimmed.isEmpty()) return current
        val now = clockMs()
        val updated = current.copy(title = trimmed, updatedAtMs = now)
        writeFeuilletMeta(dir, updated)
        touchCarnet(carnetDir, now)
        return updated
    }

    fun updateFeuilletStyle(
        carnetId: String,
        feuilletId: String,
        paperColorArgb: Int,
        gridType: GridType,
    ): FeuilletMeta? {
        val carnetDir = File(carnetsRoot, carnetId)
        val dir = File(carnetDir, feuilletId)
        if (!dir.isDirectory) return null
        val safePaper = if ((paperColorArgb and 0x00FFFFFF) == 0x00FFFFFF) {
            PaperTint.DEFAULT.argb
        } else {
            paperColorArgb
        }
        val now = clockMs()
        val current = readFeuilletMeta(dir)
        val updated = current.copy(
            paperColorArgb = safePaper,
            gridType = gridType,
            updatedAtMs = now,
        )
        writeFeuilletMeta(dir, updated)
        touchCarnet(carnetDir, now)
        return updated
    }

    /** Enregistre la taille réelle de la toile (feuillet importé ou variante). */
    fun updateFeuilletSize(carnetId: String, feuilletId: String, widthPx: Int, heightPx: Int): FeuilletMeta? {
        val carnetDir = File(carnetsRoot, carnetId)
        val dir = File(carnetDir, feuilletId)
        if (!dir.isDirectory) return null
        val updated = readFeuilletMeta(dir).copy(
            widthPx = widthPx.coerceAtLeast(0),
            heightPx = heightPx.coerceAtLeast(0),
            updatedAtMs = clockMs(),
        )
        writeFeuilletMeta(dir, updated)
        return updated
    }

    /** Note que l'état initial du feuillet vient d'une importation ORA / PSD (hors journal). */
    fun markImportedBase(carnetId: String, feuilletId: String): FeuilletMeta? {
        val dir = File(File(carnetsRoot, carnetId), feuilletId)
        if (!dir.isDirectory) return null
        val updated = readFeuilletMeta(dir).copy(importedBase = true)
        writeFeuilletMeta(dir, updated)
        return updated
    }

    fun markFeuilletOpened(carnetId: String, feuilletId: String) {
        val carnetDir = File(carnetsRoot, carnetId)
        val dir = File(carnetDir, feuilletId)
        if (!dir.isDirectory) return
        val now = clockMs()
        val current = readFeuilletMeta(dir)
        writeFeuilletMeta(dir, current.copy(updatedAtMs = now))
        touchCarnet(carnetDir, now)
    }

    fun duplicateFeuillet(
        carnetId: String,
        feuilletId: String,
        copySuffix: String = "copie",
    ): FeuilletEntry? {
        val carnetDir = File(carnetsRoot, carnetId)
        val srcDir = File(carnetDir, feuilletId)
        if (!srcDir.isDirectory) return null
        val srcMeta = readFeuilletMeta(srcDir)
        val newId = uniqueId("feuillet", carnetDir)
        val dstDir = File(carnetDir, newId)
        copyDirectoryRecursively(srcDir, dstDir)
        val now = clockMs()
        val newMeta = srcMeta.copy(
            id = newId,
            title = "${srcMeta.title} ($copySuffix)",
            createdAtMs = now,
            updatedAtMs = now,
        )
        writeFeuilletMeta(dstDir, newMeta)
        touchCarnet(carnetDir, now)
        return FeuilletEntry(
            carnetId = carnetId,
            meta = newMeta,
            dir = dstDir,
            thumbFile = File(dstDir, THUMB_FILE),
        )
    }

    fun deleteFeuillet(carnetId: String, feuilletId: String): Boolean {
        val carnetDir = File(carnetsRoot, carnetId)
        val dir = File(carnetDir, feuilletId)
        if (!dir.isDirectory) return false
        val ok = dir.deleteRecursively()
        if (ok) {
            touchCarnet(carnetDir, clockMs())
        }
        return ok
    }

    /**
     * Garantit l'existence d'au moins un carnet et d'un feuillet pour le premier démarrage.
     */
    fun ensureInitialFeuillet(
        defaultCarnetTitle: String = DEFAULT_CARNET_TITLE,
        defaultFeuilletTitle: String = DEFAULT_FEUILLET_TITLE,
        widthPx: Int = 0,
        heightPx: Int = 0,
    ): FeuilletEntry {
        val existing = listCarnets()
        val carnet = existing.firstOrNull() ?: createCarnet(defaultCarnetTitle)
        val firstSheet = carnet.feuillets.firstOrNull()
        if (firstSheet != null) return firstSheet
        return createFeuillet(
            carnetId = carnet.meta.id,
            title = defaultFeuilletTitle,
            paperColorArgb = PaperTint.DEFAULT.argb,
            gridType = GridType.NONE,
            widthPx = widthPx,
            heightPx = heightPx,
        )!!
    }

    fun readCarnetMeta(carnetDir: File): CarnetMeta {
        val file = File(carnetDir, META_FILE)
        val fallbackTime = carnetDir.lastModified().takeIf { it > 0L } ?: clockMs()
        val map = runCatching {
            if (file.isFile) SimpleJson.parseObjectOrNull(file.readText(Charsets.UTF_8)) else null
        }.getOrNull()

        val title = (map?.get("title") as? String)?.takeIf { it.isNotBlank() }
            ?: carnetDir.name
        val cover = ((map?.get("coverColorArgb") as? Number)?.toLong()?.toInt())
            ?: CarnetMeta.DEFAULT_COVER_COLOR
        val created = (map?.get("createdAtMs") as? Number)?.toLong()?.takeIf { it > 0L }
            ?: fallbackTime
        val updated = (map?.get("updatedAtMs") as? Number)?.toLong()?.takeIf { it > 0L }
            ?: created
        return CarnetMeta(
            id = carnetDir.name,
            title = title,
            coverColorArgb = cover,
            createdAtMs = created,
            updatedAtMs = updated,
        )
    }

    fun readFeuilletMeta(feuilletDir: File): FeuilletMeta {
        val file = File(feuilletDir, META_FILE)
        val fallbackTime = feuilletDir.lastModified().takeIf { it > 0L } ?: clockMs()
        val map = runCatching {
            if (file.isFile) SimpleJson.parseObjectOrNull(file.readText(Charsets.UTF_8)) else null
        }.getOrNull()

        val title = (map?.get("title") as? String)?.takeIf { it.isNotBlank() }
            ?: feuilletDir.name
        val rawPaper = ((map?.get("paperColorArgb") as? Number)?.toLong()?.toInt())
            ?: PaperTint.DEFAULT.argb
        val paper = if ((rawPaper and 0x00FFFFFF) == 0x00FFFFFF) {
            PaperTint.DEFAULT.argb
        } else {
            rawPaper
        }
        val gridCode = (map?.get("gridType") as? Number)?.toInt() ?: 0
        val widthPx = ((map?.get("widthPx") as? Number)?.toInt() ?: 0).coerceAtLeast(0)
        val heightPx = ((map?.get("heightPx") as? Number)?.toInt() ?: 0).coerceAtLeast(0)
        val created = (map?.get("createdAtMs") as? Number)?.toLong()?.takeIf { it > 0L }
            ?: fallbackTime
        val updated = (map?.get("updatedAtMs") as? Number)?.toLong()?.takeIf { it > 0L }
            ?: created
        return FeuilletMeta(
            id = feuilletDir.name,
            title = title,
            paperColorArgb = paper,
            gridType = GridType.fromCode(gridCode),
            widthPx = widthPx,
            heightPx = heightPx,
            createdAtMs = created,
            updatedAtMs = updated,
            view = SavedView.fromJson(map),
            importedBase = map?.get("importedBase") == true,
            reference = fr.pilmil.esquisse.reference.ReferenceState.fromJson(map),
            animationMode = map?.get("animationMode") == true,
            animationFps = ((map?.get("animationFps") as? Number)?.toInt() ?: 12).coerceIn(4, 24),
            animationBgLayerId = (map?.get("animationBgLayerId") as? Number)?.toInt() ?: -1,
            perspective = fr.pilmil.esquisse.atelier.PerspectiveGuideState.fromJson(map),
        )
    }

    /** Écrit la vue du feuillet sans toucher à `updatedAtMs` (la vue n'est pas une modification). */
    fun saveFeuilletView(feuilletDir: File, view: SavedView) {
        synchronized(VIEW_LOCK) {
            if (!File(feuilletDir, META_FILE).isFile) return
            val current = readFeuilletMeta(feuilletDir)
            writeFeuilletMeta(feuilletDir, current.copy(view = view))
        }
    }

    /** Écrit l'état de la fenêtre de référence (null : retirée) sans toucher à `updatedAtMs`. */
    fun saveFeuilletReference(feuilletDir: File, reference: fr.pilmil.esquisse.reference.ReferenceState?) {
        synchronized(VIEW_LOCK) {
            if (!File(feuilletDir, META_FILE).isFile) return
            val current = readFeuilletMeta(feuilletDir)
            writeFeuilletMeta(feuilletDir, current.copy(reference = reference))
        }
    }

    /** Persiste les options d'animation image par image sans toucher à `updatedAtMs`. */
    fun saveFeuilletAnimation(feuilletDir: File, mode: Boolean, fps: Int, bgLayerId: Int) {
        synchronized(VIEW_LOCK) {
            if (!File(feuilletDir, META_FILE).isFile) return
            val current = readFeuilletMeta(feuilletDir)
            writeFeuilletMeta(
                feuilletDir,
                current.copy(animationMode = mode, animationFps = fps.coerceIn(4, 24), animationBgLayerId = bgLayerId),
            )
        }
    }

    /** Persiste les guides de perspective du feuillet sans toucher à `updatedAtMs`. */
    fun saveFeuilletPerspective(feuilletDir: File, perspective: fr.pilmil.esquisse.atelier.PerspectiveGuideState) {
        synchronized(VIEW_LOCK) {
            if (!File(feuilletDir, META_FILE).isFile) return
            val current = readFeuilletMeta(feuilletDir)
            writeFeuilletMeta(feuilletDir, current.copy(perspective = perspective))
        }
    }

    private fun writeCarnetMeta(carnetDir: File, meta: CarnetMeta) {
        val content = SimpleJson.formatObject(
            linkedMapOf<String, Any?>(
                "id" to meta.id,
                "title" to meta.title,
                "coverColorArgb" to meta.coverColorArgb,
                "createdAtMs" to meta.createdAtMs,
                "updatedAtMs" to meta.updatedAtMs,
            ),
        )
        atomicWriteText(File(carnetDir, META_FILE), content)
    }

    private fun writeFeuilletMeta(feuilletDir: File, meta: FeuilletMeta) {
        val content = SimpleJson.formatObject(
            linkedMapOf<String, Any?>(
                "id" to meta.id,
                "title" to meta.title,
                "paperColorArgb" to meta.paperColorArgb,
                "gridType" to meta.gridType.engineCode,
                "widthPx" to meta.widthPx,
                "heightPx" to meta.heightPx,
                "createdAtMs" to meta.createdAtMs,
                "updatedAtMs" to meta.updatedAtMs,
            ).apply {
                meta.view?.let { putAll(it.toJsonFields()) }
                meta.reference?.let { putAll(it.toJsonFields()) }
                if (meta.importedBase) put("importedBase", true)
                if (meta.animationMode) {
                    put("animationMode", true)
                    put("animationFps", meta.animationFps)
                    put("animationBgLayerId", meta.animationBgLayerId)
                }
                meta.perspective?.takeIf { it.vpCount > 0 }?.let { putAll(it.toJsonFields()) }
            },
        )
        atomicWriteText(File(feuilletDir, META_FILE), content)
    }

    private fun touchCarnet(carnetDir: File, now: Long) {
        val meta = readCarnetMeta(carnetDir)
        writeCarnetMeta(carnetDir, meta.copy(updatedAtMs = now))
    }

    private fun uniqueId(prefix: String, parent: File): String {
        var candidate: String
        do {
            val short = UUID.randomUUID().toString().substring(0, 8)
            candidate = "$prefix-$short"
        } while (File(parent, candidate).exists())
        return candidate
    }

    companion object {
        const val CARNETS_DIR = "carnets"
        private val VIEW_LOCK = Any()
        const val META_FILE = "meta.json"
        const val THUMB_FILE = "thumb.png"
        const val DEFAULT_CARNET_TITLE = "My notebook"
        const val DEFAULT_FEUILLET_TITLE = "Sheet 1"

        fun atomicWriteBytes(target: File, bytes: ByteArray) {
            target.parentFile?.mkdirs()
            val tmp = File(target.parentFile, ".${target.name}.tmp")
            tmp.writeBytes(bytes)
            moveReplacing(tmp, target)
        }

        private fun atomicWriteText(target: File, text: String) {
            atomicWriteBytes(target, text.toByteArray(Charsets.UTF_8))
        }

        private fun moveReplacing(src: File, dst: File) {
            try {
                Files.move(
                    src.toPath(),
                    dst.toPath(),
                    StandardCopyOption.REPLACE_EXISTING,
                    StandardCopyOption.ATOMIC_MOVE,
                )
            } catch (_: Exception) {
                try {
                    Files.move(src.toPath(), dst.toPath(), StandardCopyOption.REPLACE_EXISTING)
                } catch (_: Exception) {
                    if (dst.exists()) dst.delete()
                    src.renameTo(dst)
                }
            }
        }

        private fun copyDirectoryRecursively(src: File, dst: File) {
            dst.mkdirs()
            val children = src.listFiles() ?: return
            for (child in children) {
                if (child.name.endsWith(".tmp")) continue
                val target = File(dst, child.name)
                if (child.isDirectory) {
                    copyDirectoryRecursively(child, target)
                } else {
                    child.copyTo(target, overwrite = true)
                }
            }
        }
    }
}
