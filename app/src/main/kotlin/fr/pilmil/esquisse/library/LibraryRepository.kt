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

    fun deleteFeuillet(carnetId: String, feuilletId: String): Boolean {
        val carnetDir = File(carnetsRoot, carnetId)
        val dir = File(carnetDir, feuilletId)
        if (!dir.isDirectory) return false
        // Les variantes d'un feuillet supprimé se rattachent à son propre parent (comme une branche Git dont on
        // supprime l'intermédiaire) ; un décalque qui le visait est retiré.
        val removed = readFeuilletMeta(dir)
        for (other in listFeuillets(carnetDir)) {
            if (other.meta.id == feuilletId) continue
            var m = other.meta
            if (m.parentId == feuilletId) {
                m = m.copy(parentId = removed.parentId, forkStep = if (removed.parentId != null) removed.forkStep else 0)
            }
            if (m.traceSheetId == feuilletId) m = m.copy(traceSheetId = null)
            if (m != other.meta) writeFeuilletMeta(other.dir, m)
        }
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
     */
    fun adoptVariant(carnetId: String, variantId: String, previousBranchName: String): Boolean {
        val carnetDir = File(carnetsRoot, carnetId)
        val vDir = File(carnetDir, variantId)
        if (!vDir.isDirectory) return false
        val v = readFeuilletMeta(vDir)
        val parentId = v.parentId ?: return false
        val pDir = File(carnetDir, parentId)
        if (!pDir.isDirectory) return false
        val p = readFeuilletMeta(pDir)
        val now = clockMs()
        writeFeuilletMeta(
            vDir,
            v.copy(
                title = p.title,
                parentId = p.parentId,
                forkStep = p.forkStep,
                branchName = p.branchName,
                updatedAtMs = now,
            ),
        )
        writeFeuilletMeta(
            pDir,
            p.copy(
                title = v.title,
                parentId = variantId,
                forkStep = v.forkStep,
                branchName = previousBranchName.trim().take(60).ifEmpty { null },
            ),
        )
        touchCarnet(carnetDir, now)
        return true
    }

    // ---- Réglages du feuillet (calques verrouillés, timelapse, papier, repères, décalque) ----

    fun saveFeuilletLayerFlags(feuilletDir: File, locked: List<Int>, timelapseHidden: List<Int>) =
        editFeuilletDir(feuilletDir) { it.copy(lockedLayers = locked.distinct(), timelapseHiddenLayers = timelapseHidden.distinct()) }

    fun saveLayerFolders(feuilletDir: File, folders: List<LayerFolder>) =
        editFeuilletDir(feuilletDir) { it.copy(layerFolders = folders) }

    fun saveFeuilletPaper(feuilletDir: File, paperGrain: Float, paperTexture: Int) =
        editFeuilletDir(feuilletDir) { it.copy(paperGrain = paperGrain, paperTexture = paperTexture) }

    fun saveFeuilletGuides(feuilletDir: File, guidesX: List<Float>, guidesY: List<Float>) =
        editFeuilletDir(feuilletDir) { it.copy(guidesX = guidesX, guidesY = guidesY) }

    fun saveFeuilletTrace(feuilletDir: File, traceSheetId: String?, opacity: Float) =
        editFeuilletDir(feuilletDir) { it.copy(traceSheetId = traceSheetId, traceOpacity = opacity.coerceIn(0.05f, 1f)) }

    // ---- Ordre des feuillets ----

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
            parentId = (map?.get("parentId") as? String)?.takeIf { it.isNotBlank() && it != feuilletDir.name },
            forkStep = ((map?.get("forkStep") as? Number)?.toInt() ?: 0).coerceAtLeast(0),
            branchName = (map?.get("branchName") as? String)?.takeIf { it.isNotBlank() },
            lockedLayers = intList(map?.get("lockedLayers")),
            layerFolders = readLayerFolders(map?.get("layerFolders")),
            timelapseHiddenLayers = intList(map?.get("timelapseHiddenLayers")),
            paperGrain = ((map?.get("paperGrain") as? Number)?.toFloat() ?: -1f).let { if (it < 0f) -1f else it.coerceAtMost(1f) },
            paperTexture = ((map?.get("paperTexture") as? Number)?.toInt() ?: 0).coerceAtLeast(0),
            guidesX = floatList(map?.get("guidesX")),
            guidesY = floatList(map?.get("guidesY")),
            traceSheetId = (map?.get("traceSheetId") as? String)?.takeIf { it.isNotBlank() && it != feuilletDir.name },
            traceOpacity = ((map?.get("traceOpacity") as? Number)?.toFloat() ?: 0.35f).coerceIn(0.05f, 1f),
            workspaceMode = fr.pilmil.esquisse.atelier.WorkspaceMode.fromStorage(map?.get("workspaceMode") as? String),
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
                meta.view?.let { putAll(it.toJsonFields()) }
                meta.reference?.let { putAll(it.toJsonFields()) }
                if (meta.importedBase) put("importedBase", true)
                if (meta.animationMode) {
                    put("animationMode", true)
                    put("animationFps", meta.animationFps)
                    put("animationBgLayerId", meta.animationBgLayerId)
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
                if (meta.guidesX.isNotEmpty()) put("guidesX", meta.guidesX.map { it.toDouble() })
                if (meta.guidesY.isNotEmpty()) put("guidesY", meta.guidesY.map { it.toDouble() })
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
