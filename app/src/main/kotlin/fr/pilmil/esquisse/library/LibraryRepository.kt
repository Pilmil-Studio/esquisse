package fr.pilmil.esquisse.library

import fr.pilmil.esquisse.engine.EsquisseFiles
import fr.pilmil.esquisse.engine.ImportedPaper
import java.io.File
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.UUID

enum class TrashKind { CARNET, FEUILLET }

/** Élément de la corbeille locale ; [id] désigne l'entrée, [itemId] le carnet ou le feuillet supprimé. */
data class TrashEntry(
    val id: String,
    val kind: TrashKind,
    val itemId: String,
    val title: String,
    val carnetTitle: String,
    val deletedAtMs: Long,
)

/**
 * Gestionnaire local des carnets et feuillets dans `<root>/carnets/<carnet>/<feuillet>/`.
 * Chaque carnet et chaque feuillet dispose d'un `meta.json` écrit atomiquement et tolérant
 * aux fichiers manquants ou corrompus.
 */
class LibraryRepository(
    filesDir: File,
    private val sheetDependencies: (File) -> Set<String> = ::readSheetDependencies,
    private val clockMs: () -> Long = { System.currentTimeMillis() },
) {
    val carnetsRoot: File = File(filesDir, CARNETS_DIR)

    init {
        carnetsRoot.mkdirs()
    }

    fun listCarnets(): List<CarnetEntry> {
        if (!carnetsRoot.isDirectory) return emptyList()
        recoverTrash()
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
        recoverPendingAdoption(carnetDir)
        return listFeuilletsRaw(carnetDir)
    }

    private fun listFeuilletsRaw(carnetDir: File): List<FeuilletEntry> {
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
        recoverPendingAdoption(srcDir)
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
        physicalPaper: fr.pilmil.esquisse.engine.PaperFormat? = null,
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
            physicalPaper = physicalPaper?.takeIf { it.pixels() == (widthPx to heightPx) },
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

    /** Crée un feuillet en reprenant le format, le papier et les calques d'un [SheetTemplate]. */
    fun createFeuilletFromTemplate(
        carnetId: String,
        template: SheetTemplate,
        title: String,
    ): FeuilletEntry? {
        val entry = createFeuillet(
            carnetId = carnetId,
            title = title,
            paperColorArgb = template.paperColorArgb,
            gridType = GridType.NONE,
            widthPx = template.widthPx,
            heightPx = template.heightPx,
            physicalPaper = template.physicalPaper,
        ) ?: return null
        val updated = entry.meta.copy(
            paperTexture = template.paperTexture,
            paperGrain = template.paperGrain,
        )
        editFeuilletDir(entry.dir) { updated }
        SheetTemplateStore.writePendingLayers(entry.dir, template.layers)
        return entry.copy(meta = updated)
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
        val current = readFeuilletMeta(dir)
        val resizedPaper = current.physicalPaper?.let {
            if (widthPx == current.widthPx && heightPx == current.heightPx) it
            else if (widthPx > 0 && heightPx > 0) it.resized(widthPx, heightPx) else null
        }
        val updated = current.copy(
            physicalPaper = resizedPaper,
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
        setActiveFeuillet(carnetId, feuilletId)
    }

    // ---- Feuillet actif du carnet ----

    /** Identifiant du dernier feuillet ouvert ou adopté du carnet, ou null s'il n'a jamais été enregistré. */
    fun readActiveSheetId(carnetId: String): String? = readActiveSheetId(File(carnetsRoot, carnetId))

    private fun readActiveSheetId(carnetDir: File): String? =
        runCatching {
            File(carnetDir, ACTIVE_SHEET_FILE).takeIf { it.isFile }?.readText(Charsets.UTF_8)?.trim()
        }.getOrNull()?.takeIf { it.isNotEmpty() }

    /** Retient [feuilletId] comme feuillet (original ou variante) à rouvrir pour ce carnet. */
    fun setActiveFeuillet(carnetId: String, feuilletId: String): Boolean {
        val carnetDir = File(carnetsRoot, carnetId)
        if (feuilletId.isEmpty() || File(feuilletId).name != feuilletId || feuilletId.startsWith(".")) return false
        if (!File(carnetDir, feuilletId).isDirectory) return false
        atomicWriteText(File(carnetDir, ACTIVE_SHEET_FILE), feuilletId)
        return true
    }

    /**
     * Feuillet à rouvrir pour le carnet : le dernier ouvert ou adopté ; si cette variante a été supprimée,
     * on revient à l'original (voir [resolveActiveSheet]).
     */
    fun activeFeuillet(carnetId: String): FeuilletEntry? {
        val carnetDir = File(carnetsRoot, carnetId)
        if (!carnetDir.isDirectory) return null
        return resolveActiveSheet(readActiveSheetId(carnetDir), listFeuillets(carnetDir))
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
            parentId = null,
            forkStep = 0,
            branchName = null,
            traceSheetId = null,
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

    /** Feuillets du carnet dont un calque lié lit [feuilletId]. */
    fun feuilletDependents(carnetId: String, feuilletId: String): List<FeuilletEntry> =
        listFeuillets(carnetId).filter { it.dir.name != feuilletId && feuilletId in sheetDependencies(it.dir) }

    /** Refusé (false) tant qu'un autre feuillet du carnet dépend de celui-ci. */
    fun deleteFeuillet(carnetId: String, feuilletId: String): Boolean {
        val carnetDir = File(carnetsRoot, carnetId)
        val dir = File(carnetDir, feuilletId)
        if (!dir.isDirectory) return false
        if (feuilletDependents(carnetId, feuilletId).isNotEmpty()) return false
        val removed = readFeuilletMeta(dir)
        val ok = dir.deleteRecursively()
        if (ok) detachSheet(carnetDir, feuilletId, removed.parentId, removed.forkStep)
        return ok
    }

    // ---- Corbeille ----
    //
    // `carnets/.corbeille/<entrée>/` : `entry.json` puis `contenu/`, le dossier déplacé tel quel. La fiche est
    // écrite avec `pending` avant le déplacement, ce qui permet de terminer l'opération après un arrêt brutal.

    private val trashRoot: File get() = File(carnetsRoot, TRASH_DIR)

    fun listTrash(): List<TrashEntry> {
        recoverTrash()
        return trashEntries().mapNotNull { dir ->
            val record = readTrashRecord(dir) ?: return@mapNotNull null
            TrashEntry(
                id = dir.name,
                kind = record.kind,
                itemId = record.itemId,
                title = record.title,
                carnetTitle = record.carnetTitle,
                deletedAtMs = record.deletedAtMs,
            )
        }.sortedByDescending { it.deletedAtMs }
    }

    fun trashCarnet(carnetId: String): Boolean = synchronized(VIEW_LOCK) {
        val dir = File(carnetsRoot, carnetId)
        if (!isPlainName(carnetId) || !dir.isDirectory) return@synchronized false
        recoverPendingAdoption(dir)
        val meta = readCarnetMeta(dir)
        moveToTrash(dir, TrashRecord(TrashKind.CARNET, carnetId, carnetId, meta.title, meta.title, meta, clockMs()))
    }

    /** Comme [deleteFeuillet], refusé tant qu'un autre feuillet du carnet dépend de celui-ci. */
    fun trashFeuillet(carnetId: String, feuilletId: String): Boolean = synchronized(VIEW_LOCK) {
        val carnetDir = File(carnetsRoot, carnetId)
        val dir = File(carnetDir, feuilletId)
        if (!isPlainName(carnetId) || !isPlainName(feuilletId) || !dir.isDirectory) return@synchronized false
        if (feuilletDependents(carnetId, feuilletId).isNotEmpty()) return@synchronized false
        val meta = readFeuilletMeta(dir)
        val carnet = readCarnetMeta(carnetDir)
        val others = listFeuillets(carnetDir).filter { it.meta.id != feuilletId }
        val record = TrashRecord(
            kind = TrashKind.FEUILLET,
            carnetId = carnetId,
            itemId = feuilletId,
            title = meta.title,
            carnetTitle = carnet.title,
            carnet = carnet,
            deletedAtMs = clockMs(),
            parentId = meta.parentId,
            forkStep = meta.forkStep,
            children = others.filter { it.meta.parentId == feuilletId }.associate { it.meta.id to it.meta.forkStep },
            tracers = others.filter { it.meta.traceSheetId == feuilletId }.map { it.meta.id },
            pinned = familyRootId(carnetDir, feuilletId) in readPinnedSheetIds(carnetId),
        )
        moveToTrash(dir, record)
    }

    /**
     * Remet l'élément en place sans rien écraser. Un feuillet recrée son carnet disparu et ramène avec lui les
     * feuillets de la corbeille que ses calques liés lisent. Un nom déjà pris reçoit [restoredSuffix].
     */
    fun restoreTrash(entryId: String, restoredSuffix: String): Boolean = synchronized(VIEW_LOCK) {
        recoverTrash()
        val entry = trashEntry(entryId) ?: return@synchronized false
        val record = readTrashRecord(entry) ?: return@synchronized false
        val content = File(entry, TRASH_CONTENT)
        if (!content.isDirectory) return@synchronized false
        val carnetDir = File(carnetsRoot, record.carnetId)
        val otherCarnetTitles = carnetsRoot.listFiles { f -> f.isDirectory && !f.name.startsWith(".") }.orEmpty()
            .filter { it.name != record.carnetId }
            .map { readCarnetMeta(it).title }
        val carnetTitle = record.carnet.title.let { if (it in otherCarnetTitles) "$it ($restoredSuffix)" else it }
        var targetId = record.itemId
        var title = record.title
        if (record.kind == TrashKind.FEUILLET) {
            if (File(carnetDir, targetId).exists()) targetId = uniqueId("feuillet", carnetDir)
            val taken = listFeuillets(record.carnetId).any { it.meta.parentId == null && it.meta.title == title }
            if (record.parentId == null && taken) title = "$title ($restoredSuffix)"
        }
        val plan = record.copy(
            pending = PENDING_RESTORE,
            targetId = targetId,
            title = title,
            carnet = record.carnet.copy(title = carnetTitle),
        )
        writeTrashRecord(entry, plan)
        finishRestore(entry, plan)
    }

    fun deleteTrash(entryId: String): Boolean = synchronized(VIEW_LOCK) {
        trashEntry(entryId)?.deleteRecursively() == true
    }

    fun emptyTrash(): Boolean = synchronized(VIEW_LOCK) {
        trashEntries().fold(true) { ok, dir -> dir.deleteRecursively() && ok }
    }

    private fun trashEntries(): List<File> = trashRoot.listFiles { f -> f.isDirectory }?.toList().orEmpty()

    private fun trashEntry(entryId: String): File? =
        File(trashRoot, entryId).takeIf { isPlainName(entryId) && it.isDirectory }

    private fun isPlainName(name: String): Boolean =
        name.isNotEmpty() && !name.startsWith(".") && File(name).name == name

    private fun familyRootId(carnetDir: File, feuilletId: String): String =
        SheetOrganizer.rootIdOf(feuilletId, listFeuillets(carnetDir).associateBy { it.meta.id })

    private fun moveDirectory(src: File, dst: File): Boolean =
        runCatching { Files.move(src.toPath(), dst.toPath(), StandardCopyOption.ATOMIC_MOVE) }.isSuccess

    private fun moveToTrash(source: File, record: TrashRecord): Boolean {
        trashRoot.mkdirs()
        val entry = File(trashRoot, uniqueId("element", trashRoot))
        if (!entry.mkdir()) return false
        val plan = record.copy(pending = PENDING_DELETE)
        writeTrashRecord(entry, plan)
        if (!moveDirectory(source, File(entry, TRASH_CONTENT))) {
            entry.deleteRecursively()
            return false
        }
        finishTrash(entry, plan)
        return true
    }

    /** Détache les liens vers le feuillet déplacé ; rejouable. */
    private fun finishTrash(entry: File, record: TrashRecord) {
        val carnetDir = File(carnetsRoot, record.carnetId)
        if (record.kind == TrashKind.FEUILLET && carnetDir.isDirectory) {
            detachSheet(carnetDir, record.itemId, record.parentId, record.forkStep)
        }
        writeTrashRecord(entry, record.copy(pending = null))
    }

    private fun finishRestore(entry: File, record: TrashRecord): Boolean {
        val content = File(entry, TRASH_CONTENT)
        val carnetDir = File(carnetsRoot, record.carnetId)
        val done = if (record.kind == TrashKind.CARNET) {
            restoreCarnetContent(content, carnetDir, record)
        } else {
            restoreSheetContent(content, carnetDir, record)
        }
        if (done) entry.deleteRecursively()
        return done
    }

    private fun restoreCarnetContent(content: File, carnetDir: File, record: TrashRecord): Boolean {
        if (content.isDirectory && !carnetDir.exists()) {
            writeCarnetMeta(content, record.carnet)
            return moveDirectory(content, carnetDir)
        }
        if (!carnetDir.isDirectory) return false
        if (!content.isDirectory) return true
        // Le carnet a déjà été recréé par la restauration d'un de ses feuillets : on réunit les deux.
        val pins = readRawPinnedIds(carnetDir) + readRawPinnedIds(content)
        for (sheet in content.listFiles { f -> f.isDirectory && !f.name.startsWith(".") }.orEmpty()) {
            val target = File(carnetDir, sheet.name).takeUnless { it.exists() }
                ?: File(carnetDir, uniqueId("feuillet", carnetDir))
            if (!moveDirectory(sheet, target)) return false
        }
        writeCarnetMeta(carnetDir, record.carnet.copy(updatedAtMs = clockMs()))
        writePinnedSheetIds(carnetDir, resolvePinnedRoots(pins, listFeuillets(carnetDir)))
        return true
    }

    private fun restoreSheetContent(content: File, carnetDir: File, record: TrashRecord): Boolean {
        val targetId = record.targetId ?: record.itemId
        val target = File(carnetDir, targetId)
        ensureCarnet(carnetDir, record.carnet)
        if (content.isDirectory && !moveDirectory(content, target)) return false
        if (!target.isDirectory) return false
        writeFeuilletMeta(target, readFeuilletMeta(target).copy(title = record.title))

        // Les variantes et décalques restés tels que la suppression les a laissés reviennent à ce feuillet.
        val trashed = trashEntries().mapNotNull { dir ->
            readTrashRecord(dir)?.takeIf { it.kind == TrashKind.FEUILLET && it.carnetId == record.carnetId }
                ?.let { it.itemId to File(dir, TRASH_CONTENT) }
        }.toMap()
        fun dirOf(id: String): File? = File(carnetDir, id).takeIf { it.isDirectory } ?: trashed[id]?.takeIf { it.isDirectory }
        for ((id, forkStep) in record.children) {
            val dir = dirOf(id) ?: continue
            val meta = readFeuilletMeta(dir)
            if (meta.parentId == record.parentId) {
                writeFeuilletMeta(dir, meta.copy(id = id, parentId = targetId, forkStep = forkStep))
            }
        }
        for (id in record.tracers) {
            val dir = dirOf(id) ?: continue
            val meta = readFeuilletMeta(dir)
            if (meta.traceSheetId == null) writeFeuilletMeta(dir, meta.copy(id = id, traceSheetId = targetId))
        }
        restoreDependencies(carnetDir, target)
        if (record.pinned) setFeuilletPinned(record.carnetId, targetId, true)
        touchCarnet(carnetDir, clockMs())
        return true
    }

    private fun ensureCarnet(carnetDir: File, meta: CarnetMeta) {
        carnetDir.mkdirs()
        if (!File(carnetDir, META_FILE).isFile) writeCarnetMeta(carnetDir, meta)
    }

    private fun restoreDependencies(carnetDir: File, sheetDir: File) {
        for (id in sheetDependencies(sheetDir)) {
            val target = File(carnetDir, id)
            if (!isPlainName(id) || target.exists()) continue
            val records = trashEntries().mapNotNull { dir -> readTrashRecord(dir)?.let { dir to it } }
                .filter { it.second.carnetId == carnetDir.name }
            val own = records.firstOrNull { it.second.kind == TrashKind.FEUILLET && it.second.itemId == id }
            if (own != null) {
                val plan = own.second.copy(pending = PENDING_RESTORE, targetId = id)
                writeTrashRecord(own.first, plan)
                finishRestore(own.first, plan)
                continue
            }
            // Le feuillet lu est parti avec son carnet : il en ressort seul.
            val inCarnet = records.filter { it.second.kind == TrashKind.CARNET }
                .map { File(it.first, "$TRASH_CONTENT/$id") }
                .firstOrNull { it.isDirectory } ?: continue
            if (moveDirectory(inCarnet, target)) restoreDependencies(carnetDir, target)
        }
    }

    private fun recoverTrash() {
        if (!trashRoot.isDirectory) return
        synchronized(VIEW_LOCK) {
            for (entry in trashEntries()) {
                // Une restauration précédente du même passage a pu retirer l'entrée.
                val record = readTrashRecord(entry) ?: continue
                when (record.pending) {
                    PENDING_DELETE ->
                        if (File(entry, TRASH_CONTENT).isDirectory) finishTrash(entry, record) else entry.deleteRecursively()
                    PENDING_RESTORE -> finishRestore(entry, record)
                }
            }
        }
    }

    private fun writeTrashRecord(entry: File, record: TrashRecord) {
        atomicWriteText(File(entry, TRASH_RECORD), SimpleJson.formatObject(record.toMap()))
    }

    private fun readTrashRecord(entry: File): TrashRecord? = runCatching {
        TrashRecord.fromMap(SimpleJson.parseObjectOrNull(File(entry, TRASH_RECORD).readText(Charsets.UTF_8)))
    }.getOrNull()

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
        val firstSheet = resolveActiveSheet(readActiveSheetId(carnet.meta.id), carnet.feuillets)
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

    /**
     * Les variantes d'un feuillet retiré se rattachent à son propre parent (comme une branche Git dont on supprime
     * l'intermédiaire) ; un décalque qui le visait est retiré.
     */
    private fun detachSheet(carnetDir: File, feuilletId: String, parentId: String?, forkStep: Int) {
        for (other in listFeuillets(carnetDir)) {
            var m = other.meta
            if (m.parentId == feuilletId) {
                m = m.copy(parentId = parentId, forkStep = if (parentId != null) forkStep else 0)
            }
            if (m.traceSheetId == feuilletId) m = m.copy(traceSheetId = null)
            if (m != other.meta) writeFeuilletMeta(other.dir, m)
        }
        synchronized(VIEW_LOCK) {
            if (File(carnetDir, PINNED_SHEETS_FILE).isFile) {
                val cleaned = readRawPinnedIds(carnetDir).filterNot { it == feuilletId }
                writePinnedSheetIds(carnetDir, resolvePinnedRoots(cleaned, listFeuillets(carnetDir)))
            }
        }
        touchCarnet(carnetDir, clockMs())
        if (readActiveSheetId(carnetDir) == feuilletId) {
            // Repli vers l'original : le parent de la variante supprimée, sinon on laisse `resolveActiveSheet` choisir.
            if (parentId == null || !setActiveFeuillet(carnetDir.name, parentId)) File(carnetDir, ACTIVE_SHEET_FILE).delete()
        }
    }

    // ---- Variantes (branches) ----

    /** Prépare la variante dans un dossier masqué le temps que le moteur écrive son document. */
    fun prepareVariant(
        from: FeuilletEntry,
        title: String,
        width: Int,
        height: Int,
        step: Int,
        branchBase: String,
    ): FeuilletEntry? = synchronized(VIEW_LOCK) {
        val source = findFeuillet(from.carnetId, from.meta.id) ?: return@synchronized null
        val carnetDir = source.dir.parentFile ?: return@synchronized null
        val now = clockMs()
        val id = uniqueId("feuillet", carnetDir)
        val dir = File(carnetDir, "$VARIANT_DRAFT_PREFIX$id")
        if (!dir.mkdir()) return@synchronized null
        val siblings = listFeuillets(carnetDir)
        val branch = if (branchBase.isBlank()) null else SheetOrganizer.nextBranchName(siblings, source.meta.id, branchBase)
        val meta = FeuilletMeta(
            id = id,
            title = title.trim().ifEmpty { DEFAULT_FEUILLET_TITLE },
            paperColorArgb = source.meta.paperColorArgb,
            gridType = source.meta.gridType,
            widthPx = width.coerceAtLeast(0),
            heightPx = height.coerceAtLeast(0),
            createdAtMs = now,
            updatedAtMs = now,
            parentId = source.meta.id,
            forkStep = step.coerceAtLeast(0),
            branchName = branch?.take(60),
            paperGrain = source.meta.paperGrain,
            paperTexture = source.meta.paperTexture,
            paperGrainId = source.meta.paperGrainId,
            physicalPaper = source.meta.physicalPaper?.let {
                if (width == source.meta.widthPx && height == source.meta.heightPx) it
                else if (width > 0 && height > 0) it.resized(width, height) else null
            },
        )
        FeuilletEntry(from.carnetId, meta, dir, File(dir, THUMB_FILE))
    }

    /** Publie le feuillet complet par un renommage dans le même carnet. */
    fun publishVariant(draft: FeuilletEntry): FeuilletEntry? = synchronized(VIEW_LOCK) {
        val carnetDir = draft.dir.parentFile ?: return@synchronized null
        val parentId = draft.meta.parentId ?: return@synchronized null
        val target = File(carnetDir, draft.meta.id)
        if (draft.dir.name != "$VARIANT_DRAFT_PREFIX${draft.meta.id}" ||
            !File(draft.dir, "state.bin").isFile || target.exists() ||
            !File(carnetDir, parentId).isDirectory
        ) return@synchronized null

        writeFeuilletMeta(draft.dir, draft.meta)
        touchCarnet(carnetDir, draft.meta.updatedAtMs)
        Files.move(draft.dir.toPath(), target.toPath(), StandardCopyOption.ATOMIC_MOVE)
        draft.copy(dir = target, thumbFile = File(target, THUMB_FILE))
    }

    fun discardVariantDraft(draft: FeuilletEntry) {
        if (draft.dir.name == "$VARIANT_DRAFT_PREFIX${draft.meta.id}") draft.dir.deleteRecursively()
    }

    // ---- Pages importées ----

    /**
     * Prépare un feuillet dans un dossier masqué, le temps que le moteur y écrive la page : un arrêt brutal ne laisse
     * jamais une page vide dans la galerie. Suite : [publishImportedPage] ou [discardImportedPage].
     */
    fun prepareImportedPage(carnetId: String, title: String, width: Int, height: Int): FeuilletEntry? =
        synchronized(VIEW_LOCK) {
            val carnetDir = File(carnetsRoot, carnetId)
            if (!carnetDir.isDirectory) return@synchronized null
            val id = uniqueId("feuillet", carnetDir)
            val dir = File(carnetDir, "$IMPORT_DRAFT_PREFIX$id")
            if (!dir.mkdir()) return@synchronized null
            val now = clockMs()
            val meta = FeuilletMeta(
                id = id,
                title = title.trim().ifEmpty { DEFAULT_FEUILLET_TITLE },
                widthPx = width.coerceAtLeast(0),
                heightPx = height.coerceAtLeast(0),
                createdAtMs = now,
                updatedAtMs = now,
            )
            FeuilletEntry(carnetId, meta, dir, File(dir, THUMB_FILE))
        }

    /** Rend visible une page dont le document est écrit ; null si le document manque. */
    fun publishImportedPage(draft: FeuilletEntry): FeuilletEntry? = synchronized(VIEW_LOCK) {
        val carnetDir = draft.dir.parentFile ?: return@synchronized null
        val target = File(carnetDir, draft.meta.id)
        if (!isImportDraft(draft) || !File(draft.dir, "state.bin").isFile || target.exists()) return@synchronized null
        writeFeuilletMeta(draft.dir, draft.meta)
        Files.move(draft.dir.toPath(), target.toPath(), StandardCopyOption.ATOMIC_MOVE)
        touchCarnet(carnetDir, draft.meta.updatedAtMs)
        draft.copy(dir = target, thumbFile = File(target, THUMB_FILE))
    }

    fun discardImportedPage(draft: FeuilletEntry) {
        if (isImportDraft(draft)) draft.dir.deleteRecursively()
    }

    private fun isImportDraft(entry: FeuilletEntry): Boolean = entry.dir.name == "$IMPORT_DRAFT_PREFIX${entry.meta.id}"

    /**
     * Reprend dans la fiche le papier d'un fichier importé. La teinte est rendue opaque ; un blanc pur devient la teinte
     * par défaut, comme partout ailleurs. Le grain est borné à celui que l'appli sait afficher.
     */
    fun applyImportedPaper(carnetId: String, feuilletId: String, paper: ImportedPaper): FeuilletMeta? =
        editFeuillet(carnetId, feuilletId, touch = false) {
            val argb = paper.argb or 0xFF000000.toInt()
            val strength = if (paper.strength.isFinite()) paper.strength.coerceIn(0f, PaperTexture.MAX_GRAIN) else 0f
            it.copy(
                paperColorArgb = if (argb == 0xFFFFFFFF.toInt()) PaperTint.DEFAULT.argb else argb,
                paperGrain = strength,
                paperTexture = PaperTexture.nearest(strength).code,
                paperGrainId = paper.grainId.trim().ifEmpty { null },
            )
        }

    /** Marque [feuilletId] comme variante de [parentId], partie de l'étape [forkStep], sous le nom [branchName]. */
    fun setVariantInfo(carnetId: String, feuilletId: String, parentId: String?, forkStep: Int, branchName: String?): FeuilletMeta? =
        editFeuillet(carnetId, feuilletId, touch = false) {
            it.copy(
                parentId = parentId?.takeIf { p -> p != feuilletId },
                forkStep = forkStep.coerceAtLeast(0),
                branchName = branchName?.trim()?.take(60)?.ifEmpty { null },
            )
        }

    fun renameBranch(carnetId: String, feuilletId: String, branchName: String): FeuilletMeta? =
        editFeuillet(carnetId, feuilletId, touch = false) { it.copy(branchName = branchName.trim().take(60).ifEmpty { null }) }

    /**
     * Adopte une variante : elle prend la place de son feuillet d'origine (titre et position dans l'arbre), l'ancien
     * original devient une variante d'elle nommée [previousBranchName]. Rien n'est copié ni perdu : seules les
     * métadonnées changent, l'opération est réversible en adoptant l'autre.
     *
     * Deux fichiers changent, donc l'opération est journalisée : le plan complet est écrit atomiquement
     * (`.adoption.json`) avant toute modification, puis appliqué, puis le journal est supprimé. Après un arrêt
     * brutal, le plan est rejoué à la prochaine lecture du carnet (application idempotente, valeurs absolues).
     */
    fun adoptVariant(carnetId: String, variantId: String, previousBranchName: String): Boolean = synchronized(VIEW_LOCK) {
        val carnetDir = File(carnetsRoot, carnetId)
        recoverPendingAdoption(carnetDir)
        val vDir = File(carnetDir, variantId)
        if (!vDir.isDirectory) return@synchronized false
        val v = readFeuilletMeta(vDir)
        val parentId = v.parentId ?: return@synchronized false
        val pDir = File(carnetDir, parentId)
        if (!pDir.isDirectory) return@synchronized false
        val p = readFeuilletMeta(pDir)
        val plan = AdoptionPlan(
            variantId = variantId,
            parentId = parentId,
            nowMs = clockMs(),
            variant = SheetPatch(p.title, p.parentId, p.forkStep, p.branchName),
            parent = SheetPatch(v.title, variantId, v.forkStep, previousBranchName.trim().take(MAX_BRANCH_NAME).ifEmpty { null }),
        )
        val journal = File(carnetDir, ADOPTION_JOURNAL)
        atomicWriteText(journal, SimpleJson.formatObject(plan.toMap()))
        applyAdoption(carnetDir, plan)
        journal.delete()
        true
    }

    /** Rejoue ou abandonne une adoption interrompue (journal présent) : le carnet retrouve un arbre cohérent. */
    private fun recoverPendingAdoption(carnetDir: File) {
        val journal = File(carnetDir, ADOPTION_JOURNAL)
        if (!journal.isFile) return
        synchronized(VIEW_LOCK) {
            if (!journal.isFile) return
            // Journal illisible : il est écrit atomiquement avant toute modification, rien n'a donc été appliqué.
            val plan = runCatching {
                AdoptionPlan.fromMap(SimpleJson.parseObjectOrNull(journal.readText(Charsets.UTF_8)))
            }.getOrNull()
            if (plan != null) applyAdoption(carnetDir, plan)
            journal.delete()
        }
    }

    private fun applyAdoption(carnetDir: File, plan: AdoptionPlan) {
        val vDir = File(carnetDir, plan.variantId)
        val pDir = File(carnetDir, plan.parentId)
        if (!vDir.isDirectory || !pDir.isDirectory) return
        writeFeuilletMeta(vDir, plan.variant.applyTo(readFeuilletMeta(vDir)).copy(updatedAtMs = plan.nowMs))
        writeFeuilletMeta(pDir, plan.parent.applyTo(readFeuilletMeta(pDir)))
        if (File(carnetDir, PINNED_SHEETS_FILE).isFile) {
            writePinnedSheetIds(carnetDir, resolvePinnedRoots(readRawPinnedIds(carnetDir), listFeuilletsRaw(carnetDir)))
        }
        touchCarnet(carnetDir, plan.nowMs)
        setActiveFeuillet(carnetDir.name, plan.variantId)
    }

    // ---- Réglages du feuillet (calques verrouillés, timelapse, papier, repères, décalque) ----

    fun saveFeuilletLayerFlags(feuilletDir: File, locked: List<Int>, timelapseHidden: List<Int>) =
        editFeuilletDir(feuilletDir) { it.copy(lockedLayers = locked.distinct(), timelapseHiddenLayers = timelapseHidden.distinct()) }

    fun saveLayerFolders(feuilletDir: File, folders: List<LayerFolder>) =
        editFeuilletDir(feuilletDir) { it.copy(layerFolders = folders) }

    fun saveFeuilletPaper(feuilletDir: File, paperGrain: Float, paperTexture: Int) =
        editFeuilletDir(feuilletDir) { it.copy(paperGrain = paperGrain, paperTexture = paperTexture) }

    fun saveFeuilletComicPanels(feuilletDir: File, panels: fr.pilmil.esquisse.atelier.ComicPanelSettings?) =
        editFeuilletDir(feuilletDir) { it.copy(comicPanels = panels) }

    fun saveFeuilletGuides(feuilletDir: File, guidesX: List<Float>, guidesY: List<Float>) =
        editFeuilletDir(feuilletDir) { it.copy(guidesX = guidesX, guidesY = guidesY) }

    fun saveFeuilletTrace(feuilletDir: File, traceSheetId: String?, opacity: Float) =
        editFeuilletDir(feuilletDir) { it.copy(traceSheetId = traceSheetId, traceOpacity = opacity.coerceIn(0.05f, 1f)) }

    // ---- Ordre et épingles des feuillets ----

    /**
     * Identifiants des feuillets racines épinglés dans [carnetId].
     * Un carnet existant sans fichier d'épingles (ou fichier illisible) démarre sans épingle ;
     * les identifiants absents sont ignorés et une variante remonte à la racine de sa famille.
     */
    fun readPinnedSheetIds(carnetId: String): Set<String> {
        if (carnetId.isBlank()) return emptySet()
        val carnetDir = File(carnetsRoot, carnetId)
        if (!carnetDir.isDirectory) return emptySet()
        return resolvePinnedRoots(readRawPinnedIds(carnetDir), listFeuillets(carnetDir))
    }

    /** Lit les racines épinglées d'un [carnet] déjà chargé sans relister ses feuillets sur disque. */
    fun readPinnedSheetIds(carnet: CarnetEntry): Set<String> =
        if (carnet.dir.isDirectory) resolvePinnedRoots(readRawPinnedIds(carnet.dir), carnet.feuillets) else emptySet()

    /** Table des racines épinglées par identifiant de carnet pour une liste de [carnets]. */
    fun readPinnedByCarnet(carnets: List<CarnetEntry>): Map<String, Set<String>> =
        carnets.associate { it.meta.id to readPinnedSheetIds(it) }

    /**
     * Épingle ou désépingle la famille de [feuilletId] dans [carnetId] par écriture atomique dans un fichier
     * compagnon du carnet, sans modifier `updatedAtMs` afin que le désépinglage rende sa place initiale au feuillet.
     * Renvoie l'ensemble mis à jour des racines épinglées, ou `null` si le carnet ou le feuillet est introuvable.
     */
    fun setFeuilletPinned(carnetId: String, feuilletId: String, pinned: Boolean): Set<String>? = synchronized(VIEW_LOCK) {
        if (carnetId.isBlank() || feuilletId.isBlank()) return@synchronized null
        val carnetDir = File(carnetsRoot, carnetId)
        if (!carnetDir.isDirectory) return@synchronized null
        val sheets = listFeuillets(carnetDir)
        val byId = sheets.associateBy { it.meta.id }
        if (feuilletId !in byId) return@synchronized null
        val rootId = SheetOrganizer.rootIdOf(feuilletId, byId)
        val updated = LinkedHashSet(resolvePinnedRoots(readRawPinnedIds(carnetDir), sheets))
        if (pinned) {
            updated += rootId
        } else {
            updated -= rootId
        }
        writePinnedSheetIds(carnetDir, updated)
        updated
    }

    private fun readRawPinnedIds(carnetDir: File): List<String> {
        val file = File(carnetDir, PINNED_SHEETS_FILE)
        if (!file.isFile) return emptyList()
        val map = runCatching { SimpleJson.parseObjectOrNull(file.readText(Charsets.UTF_8)) }.getOrNull()
        return (map?.get("pinnedSheetIds") as? List<*>)
            ?.mapNotNull { (it as? String)?.takeIf(String::isNotBlank) }
            ?.distinct()
            .orEmpty()
    }

    private fun resolvePinnedRoots(rawIds: List<String>, sheets: List<FeuilletEntry>): Set<String> {
        if (rawIds.isEmpty() || sheets.isEmpty()) return emptySet()
        val byId = sheets.associateBy { it.meta.id }
        val resolved = LinkedHashSet<String>()
        for (id in rawIds) {
            if (id in byId) {
                resolved += SheetOrganizer.rootIdOf(id, byId)
            }
        }
        return resolved
    }

    private fun writePinnedSheetIds(carnetDir: File, rootIds: Set<String>) {
        val file = File(carnetDir, PINNED_SHEETS_FILE)
        if (rootIds.isEmpty()) {
            file.delete()
        } else {
            val content = SimpleJson.formatObject(
                linkedMapOf<String, Any?>("pinnedSheetIds" to rootIds.toList()),
            )
            atomicWriteText(file, content)
        }
    }

    fun setSheetSort(carnetId: String, sort: SheetSort): CarnetMeta? = editCarnet(carnetId) { it.copy(sheetSort = sort) }

    fun setSheetOrder(carnetId: String, order: List<String>): CarnetMeta? =
        editCarnet(carnetId) { it.copy(sheetSort = SheetSort.MANUAL, sheetOrder = order.distinct()) }

    private fun editCarnet(carnetId: String, change: (CarnetMeta) -> CarnetMeta): CarnetMeta? {
        val dir = File(carnetsRoot, carnetId)
        if (!dir.isDirectory) return null
        val updated = change(readCarnetMeta(dir))
        writeCarnetMeta(dir, updated)
        return updated
    }

    private fun editFeuillet(
        carnetId: String,
        feuilletId: String,
        touch: Boolean,
        change: (FeuilletMeta) -> FeuilletMeta,
    ): FeuilletMeta? {
        val carnetDir = File(carnetsRoot, carnetId)
        val dir = File(carnetDir, feuilletId)
        if (!dir.isDirectory) return null
        var updated = change(readFeuilletMeta(dir))
        if (touch) updated = updated.copy(updatedAtMs = clockMs())
        writeFeuilletMeta(dir, updated)
        return updated
    }

    /** Réglage d'affichage : écrit sans toucher à `updatedAtMs`. */
    private fun editFeuilletDir(feuilletDir: File, change: (FeuilletMeta) -> FeuilletMeta) {
        synchronized(VIEW_LOCK) {
            if (!File(feuilletDir, META_FILE).isFile) return
            writeFeuilletMeta(feuilletDir, change(readFeuilletMeta(feuilletDir)))
        }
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
            sheetSort = SheetSort.fromCode(map?.get("sheetSort") as? String),
            sheetOrder = (map?.get("sheetOrder") as? List<*>)?.mapNotNull { it as? String }.orEmpty(),
        )
    }

    fun readFeuilletMeta(feuilletDir: File, requireValidJson: Boolean = false): FeuilletMeta {
        val file = File(feuilletDir, META_FILE)
        val fallbackTime = feuilletDir.lastModified().takeIf { it > 0L } ?: clockMs()
        val map = runCatching {
            if (file.isFile) SimpleJson.parseObjectOrNull(file.readText(Charsets.UTF_8)) else null
        }.getOrNull()
        if (requireValidJson) requireNotNull(map) { "meta.json illisible" }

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
            animationHolds = fr.pilmil.esquisse.atelier.AnimationTiming.readHolds(map?.get("animationHolds")),
            perspective = fr.pilmil.esquisse.atelier.PerspectiveGuideState.fromJson(map),
            parentId = (map?.get("parentId") as? String)?.takeIf { it.isNotBlank() && it != feuilletDir.name },
            forkStep = ((map?.get("forkStep") as? Number)?.toInt() ?: 0).coerceAtLeast(0),
            branchName = (map?.get("branchName") as? String)?.takeIf { it.isNotBlank() },
            lockedLayers = intList(map?.get("lockedLayers")),
            layerFolders = readLayerFolders(map?.get("layerFolders")),
            timelapseHiddenLayers = intList(map?.get("timelapseHiddenLayers")),
            paperGrain = ((map?.get("paperGrain") as? Number)?.toFloat() ?: -1f).let { if (it < 0f) -1f else it.coerceAtMost(1f) },
            paperTexture = ((map?.get("paperTexture") as? Number)?.toInt() ?: 0).coerceAtLeast(0),
            paperGrainId = (map?.get("paperGrainId") as? String)?.takeIf { it.isNotBlank() },
            guidesX = floatList(map?.get("guidesX")),
            comicPanels = fr.pilmil.esquisse.atelier.ComicPanelSettings.fromJson(map?.get("comicPanels")),
            guidesY = floatList(map?.get("guidesY")),
            traceSheetId = (map?.get("traceSheetId") as? String)?.takeIf { it.isNotBlank() && it != feuilletDir.name },
            traceOpacity = ((map?.get("traceOpacity") as? Number)?.toFloat() ?: 0.35f).coerceIn(0.05f, 1f),
            workspaceMode = fr.pilmil.esquisse.atelier.WorkspaceMode.fromStorage(map?.get("workspaceMode") as? String),
            physicalPaper = (map?.get("physicalPaper") as? Map<*, *>)?.let { raw ->
                val w = (raw["widthMm"] as? Number)?.toDouble() ?: return@let null
                val h = (raw["heightMm"] as? Number)?.toDouble() ?: return@let null
                val dpi = (raw["dpi"] as? Number)?.toInt() ?: return@let null
                fr.pilmil.esquisse.engine.PaperFormat(w, h, dpi).takeIf { it.pixels() == (widthPx to heightPx) }
            },
        )
    }

    private fun readLayerFolders(raw: Any?): List<LayerFolder> {
        val assigned = mutableSetOf<Int>()
        val folders = mutableSetOf<String>()
        return (raw as? List<*>)?.mapNotNull { item ->
            val entry = item as? Map<*, *> ?: return@mapNotNull null
            val id = (entry["id"] as? String)?.takeIf { it.isNotBlank() } ?: return@mapNotNull null
            val name = (entry["name"] as? String)?.trim()?.take(60)?.takeIf { it.isNotEmpty() } ?: return@mapNotNull null
            if (!folders.add(id)) return@mapNotNull null
            LayerFolder(
                id, name, intList(entry["layers"]).filter { it in 1..0xFFFF && assigned.add(it) },
                hidden = entry["hidden"] == true,
            )
        }.orEmpty()
    }

    private fun intList(raw: Any?): List<Int> =
        (raw as? List<*>)?.mapNotNull { (it as? Number)?.toInt() }?.distinct().orEmpty()

    private fun floatList(raw: Any?): List<Float> =
        (raw as? List<*>)?.mapNotNull { (it as? Number)?.toFloat()?.takeIf { v -> v.isFinite() } }.orEmpty()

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
    fun saveFeuilletAnimation(feuilletDir: File, mode: Boolean, fps: Int, bgLayerId: Int, holds: Map<Int, Int>) {
        synchronized(VIEW_LOCK) {
            if (!File(feuilletDir, META_FILE).isFile) return
            val current = readFeuilletMeta(feuilletDir)
            writeFeuilletMeta(
                feuilletDir,
                current.copy(
                    animationMode = mode,
                    animationFps = fps.coerceIn(4, 24),
                    animationBgLayerId = bgLayerId,
                    animationHolds = holds,
                ),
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

    /** Persiste le mode d'espace de travail du feuillet sans toucher à `updatedAtMs`. */
    fun saveFeuilletWorkspaceMode(feuilletDir: File, mode: fr.pilmil.esquisse.atelier.WorkspaceMode) {
        synchronized(VIEW_LOCK) {
            if (!File(feuilletDir, META_FILE).isFile) return
            val current = readFeuilletMeta(feuilletDir)
            writeFeuilletMeta(feuilletDir, current.copy(workspaceMode = mode))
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
            ).apply {
                if (meta.sheetSort != SheetSort.RECENT) put("sheetSort", meta.sheetSort.code)
                if (meta.sheetOrder.isNotEmpty()) put("sheetOrder", meta.sheetOrder)
            },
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
                meta.physicalPaper?.let { put("physicalPaper", mapOf("widthMm" to it.widthMm, "heightMm" to it.heightMm, "dpi" to it.dpi)) }
                meta.view?.let { putAll(it.toJsonFields()) }
                meta.reference?.let { putAll(it.toJsonFields()) }
                if (meta.importedBase) put("importedBase", true)
                if (meta.animationMode) put("animationMode", true)
                if (meta.animationFps != 12) put("animationFps", meta.animationFps)
                if (meta.animationBgLayerId != -1) put("animationBgLayerId", meta.animationBgLayerId)
                if (meta.animationHolds.isNotEmpty()) {
                    put("animationHolds", meta.animationHolds.mapKeys { (id, _) -> id.toString() })
                }
                meta.perspective?.takeIf { it.vpCount > 0 }?.let { putAll(it.toJsonFields()) }
                meta.parentId?.let {
                    put("parentId", it)
                    put("forkStep", meta.forkStep)
                }
                meta.branchName?.let { put("branchName", it) }
                if (meta.lockedLayers.isNotEmpty()) put("lockedLayers", meta.lockedLayers)
                if (meta.layerFolders.isNotEmpty()) {
                    put("layerFolders", meta.layerFolders.map {
                        mapOf("id" to it.id, "name" to it.name, "layers" to it.layerIds, "hidden" to it.hidden)
                    })
                }
                if (meta.timelapseHiddenLayers.isNotEmpty()) put("timelapseHiddenLayers", meta.timelapseHiddenLayers)
                if (meta.paperGrain >= 0f) put("paperGrain", meta.paperGrain.toDouble())
                if (meta.paperTexture != 0) put("paperTexture", meta.paperTexture)
                meta.paperGrainId?.let { put("paperGrainId", it) }
                if (meta.guidesX.isNotEmpty()) put("guidesX", meta.guidesX.map { it.toDouble() })
                if (meta.guidesY.isNotEmpty()) put("guidesY", meta.guidesY.map { it.toDouble() })
                meta.comicPanels?.let { put("comicPanels", it.toJson()) }
                meta.traceSheetId?.let {
                    put("traceSheetId", it)
                    put("traceOpacity", meta.traceOpacity.toDouble())
                }
                if (meta.workspaceMode != fr.pilmil.esquisse.atelier.WorkspaceMode.CARNET) {
                    put("workspaceMode", meta.workspaceMode.toStorage())
                }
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
        private const val VARIANT_DRAFT_PREFIX = ".variante-"
        private const val IMPORT_DRAFT_PREFIX = ".import-"
        private const val ADOPTION_JOURNAL = ".adoption.json"
        private const val ACTIVE_SHEET_FILE = ".active-sheet"
        const val PINNED_SHEETS_FILE = "pinned-sheets.json"
        private const val MAX_BRANCH_NAME = 60
        private const val TRASH_DIR = ".corbeille"
        private const val TRASH_CONTENT = "contenu"
        private const val TRASH_RECORD = "entry.json"
        private const val PENDING_DELETE = "delete"
        private const val PENDING_RESTORE = "restore"
        const val META_FILE = "meta.json"
        const val THUMB_FILE = "thumb.png"
        const val DEFAULT_CARNET_TITLE = "My notebook"
        const val DEFAULT_FEUILLET_TITLE = "Sheet 1"

        /**
         * Feuillet à rouvrir parmi [sheets]. [storedId] présent : ce feuillet. [storedId] absent des feuillets
         * (variante supprimée) : l'original le plus récent, c'est-à-dire sans parent présent, sinon le plus récent.
         * Rien d'enregistré : le feuillet le plus récemment modifié.
         */
        fun resolveActiveSheet(storedId: String?, sheets: List<FeuilletEntry>): FeuilletEntry? {
            if (sheets.isEmpty()) return null
            val byId = sheets.associateBy { it.meta.id }
            storedId?.let { byId[it] }?.let { return it }
            val pool = if (storedId == null) sheets else sheets.filter { it.meta.parentId?.let(byId::containsKey) != true }
            return (pool.ifEmpty { sheets }).maxByOrNull { it.meta.updatedAtMs }
        }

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

/** Dépendances lues dans le `state.bin` du feuillet ; vide sans la bibliothèque native (tests JVM). */
internal fun readSheetDependencies(feuilletDir: File): Set<String> = try {
    EsquisseFiles.sheetDependencies(feuilletDir.absolutePath)
} catch (_: LinkageError) {
    emptySet()
}

/** Champs d'arbre d'un feuillet écrasés par une adoption (valeurs absolues, donc rejouables). */
private data class SheetPatch(val title: String, val parentId: String?, val forkStep: Int, val branchName: String?) {
    fun applyTo(meta: FeuilletMeta): FeuilletMeta =
        meta.copy(title = title, parentId = parentId, forkStep = forkStep, branchName = branchName)

    fun toMap(): Map<String, Any?> = linkedMapOf<String, Any?>("title" to title, "forkStep" to forkStep).apply {
        parentId?.let { put("parentId", it) }
        branchName?.let { put("branchName", it) }
    }

    companion object {
        fun fromMap(raw: Any?): SheetPatch? {
            val map = raw as? Map<*, *> ?: return null
            return SheetPatch(
                title = (map["title"] as? String)?.takeIf { it.isNotBlank() } ?: return null,
                parentId = (map["parentId"] as? String)?.takeIf { it.isNotBlank() },
                forkStep = ((map["forkStep"] as? Number)?.toInt() ?: 0).coerceAtLeast(0),
                branchName = (map["branchName"] as? String)?.takeIf { it.isNotBlank() },
            )
        }
    }
}

/** Plan complet d'une adoption de variante, écrit dans le journal avant la première modification. */
private data class AdoptionPlan(
    val variantId: String,
    val parentId: String,
    val nowMs: Long,
    val variant: SheetPatch,
    val parent: SheetPatch,
) {
    fun toMap(): Map<String, Any?> = linkedMapOf(
        "variantId" to variantId,
        "parentId" to parentId,
        "nowMs" to nowMs,
        "variant" to variant.toMap(),
        "parent" to parent.toMap(),
    )

    companion object {
        fun fromMap(map: Map<String, Any?>?): AdoptionPlan? {
            map ?: return null
            return AdoptionPlan(
                variantId = (map["variantId"] as? String)?.takeIf { it.isNotBlank() } ?: return null,
                parentId = (map["parentId"] as? String)?.takeIf { it.isNotBlank() } ?: return null,
                nowMs = (map["nowMs"] as? Number)?.toLong() ?: return null,
                variant = SheetPatch.fromMap(map["variant"]) ?: return null,
                parent = SheetPatch.fromMap(map["parent"]) ?: return null,
            )
        }
    }
}

/** Fiche d'une entrée de corbeille : de quoi remettre l'élément à sa place et finir une opération interrompue. */
private data class TrashRecord(
    val kind: TrashKind,
    val carnetId: String,
    val itemId: String,
    val title: String,
    val carnetTitle: String,
    val carnet: CarnetMeta,
    val deletedAtMs: Long,
    val parentId: String? = null,
    val forkStep: Int = 0,
    /** Variantes directes au moment de la suppression, avec leur étape de départ. */
    val children: Map<String, Int> = emptyMap(),
    val tracers: List<String> = emptyList(),
    val pinned: Boolean = false,
    val pending: String? = null,
    val targetId: String? = null,
) {
    fun toMap(): Map<String, Any?> = linkedMapOf<String, Any?>(
        "kind" to kind.name.lowercase(),
        "carnetId" to carnetId,
        "itemId" to itemId,
        "title" to title,
        "carnetTitle" to carnetTitle,
        "newCarnetTitle" to carnet.title,
        "cover" to carnet.coverColorArgb,
        "createdAtMs" to carnet.createdAtMs,
        "updatedAtMs" to carnet.updatedAtMs,
        "sheetSort" to carnet.sheetSort.code,
        "sheetOrder" to carnet.sheetOrder,
        "deletedAtMs" to deletedAtMs,
        "forkStep" to forkStep,
        "children" to children,
        "tracers" to tracers,
        "pinned" to pinned,
    ).apply {
        parentId?.let { put("parentId", it) }
        pending?.let { put("pending", it) }
        targetId?.let { put("targetId", it) }
    }

    companion object {
        fun fromMap(map: Map<String, Any?>?): TrashRecord? {
            map ?: return null
            fun text(key: String) = (map[key] as? String)?.takeIf { it.isNotBlank() }
            fun number(key: String) = (map[key] as? Number)?.toLong() ?: 0L
            val kind = TrashKind.entries.firstOrNull { it.name.lowercase() == map["kind"] } ?: return null
            val carnetId = text("carnetId") ?: return null
            val itemId = text("itemId") ?: return null
            val title = text("title") ?: itemId
            val carnetTitle = text("carnetTitle") ?: carnetId
            return TrashRecord(
                kind = kind,
                carnetId = carnetId,
                itemId = itemId,
                title = title,
                carnetTitle = carnetTitle,
                carnet = CarnetMeta(
                    id = carnetId,
                    title = text("newCarnetTitle") ?: carnetTitle,
                    coverColorArgb = (map["cover"] as? Number)?.toLong()?.toInt() ?: CarnetMeta.DEFAULT_COVER_COLOR,
                    createdAtMs = number("createdAtMs"),
                    updatedAtMs = number("updatedAtMs"),
                    sheetSort = SheetSort.fromCode(text("sheetSort")),
                    sheetOrder = (map["sheetOrder"] as? List<*>)?.mapNotNull { it as? String }.orEmpty(),
                ),
                deletedAtMs = number("deletedAtMs"),
                parentId = text("parentId"),
                forkStep = number("forkStep").toInt(),
                children = (map["children"] as? Map<*, *>)?.entries?.mapNotNull { (id, step) ->
                    (id as? String)?.let { it to ((step as? Number)?.toInt() ?: 0) }
                }?.toMap().orEmpty(),
                tracers = (map["tracers"] as? List<*>)?.mapNotNull { it as? String }.orEmpty(),
                pinned = map["pinned"] == true,
                pending = text("pending"),
                targetId = text("targetId"),
            )
        }
    }
}
