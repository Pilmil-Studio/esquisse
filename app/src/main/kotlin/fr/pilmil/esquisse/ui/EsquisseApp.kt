package fr.pilmil.esquisse.ui

import android.provider.DocumentsContract
import android.widget.Toast
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.core.view.WindowCompat
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.SheetOps
import fr.pilmil.esquisse.atelier.WorkspaceMode
import fr.pilmil.esquisse.backup.CarnetBackupException
import fr.pilmil.esquisse.backup.CarnetBackupVault
import fr.pilmil.esquisse.backup.JournalArchiveException
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.export.HeadlessSheetBands
import fr.pilmil.esquisse.export.PdfNotebookExporter
import fr.pilmil.esquisse.export.PdfSheetInput
import fr.pilmil.esquisse.library.CarnetEntry
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.TrashEntry
import fr.pilmil.esquisse.library.GridType
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.PaperTint
import fr.pilmil.esquisse.library.SheetOrganizer
import fr.pilmil.esquisse.library.SheetSort
import fr.pilmil.esquisse.library.ThumbnailService
import fr.pilmil.esquisse.prefs.OnboardingState
import fr.pilmil.esquisse.prefs.OnboardingStep
import fr.pilmil.esquisse.prefs.UserPreferencesStore
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull

private enum class AppRoute {
    WELCOME,
    GALLERY,
    CANVAS,
}

@Composable
fun EsquisseApp(
    launchNewSketch: Boolean,
    onCanvasCreated: (EsquisseCanvasView?) -> Unit,
    externalImageUri: android.net.Uri? = null,
    onExternalImageConsumed: () -> Unit = {},
    showOpeningVeil: Boolean = true,
    externalSplashActive: Boolean = false,
    onInitialScreenReady: () -> Unit = {},
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val prefsStore = remember(context) { UserPreferencesStore(context) }
    val repository = remember(context) { LibraryRepository(context.filesDir) }
    val backupVault = remember(repository) { CarnetBackupVault(repository) }
    val prefsOrNull by prefsStore.preferencesFlow.collectAsState(initial = null)

    val dm = context.resources.displayMetrics
    val sessionBudgetFlow = remember(context, dm.widthPixels, dm.heightPixels) {
        MemoryBudget.sessionBudgetFlow(
            context,
            dm.widthPixels.coerceAtLeast(MemoryBudget.FALLBACK_CANVAS_WIDTH),
            dm.heightPixels.coerceAtLeast(MemoryBudget.FALLBACK_CANVAS_HEIGHT),
        )
    }
    // Suit le classement de l'appareil ; le feuillet déjà ouvert garde le budget de son ouverture.
    val memoryBudget = rememberSessionBudget(dm.widthPixels, dm.heightPixels)
    val defaultPortraitSize = remember(memoryBudget) {
        MemoryBudget.defaultPortraitCanvasSize(memoryBudget, dm.widthPixels, dm.heightPixels)
    }
    val sheetOps = remember(repository, memoryBudget, sessionBudgetFlow) {
        SheetOps(repository, memoryBudget, sessionBudgetFlow)
    }
    val capabilitiesFlow = remember(sheetOps) { sheetOps.capabilitiesFlow() }
    val capabilities by capabilitiesFlow.collectAsState(initial = null)

    var route by rememberSaveable { mutableStateOf<AppRoute?>(null) }
    var activeCarnetId by rememberSaveable { mutableStateOf("") }
    var activeFeuilletId by rememberSaveable { mutableStateOf("") }
    var activePromptBanner by rememberSaveable { mutableStateOf<String?>(null) }

    var carnets by remember { mutableStateOf<List<CarnetEntry>>(emptyList()) }
    var pinnedByCarnet by remember { mutableStateOf<Map<String, Set<String>>>(emptyMap()) }
    val templateStore = remember(context) {
        fr.pilmil.esquisse.library.SheetTemplateStore(
            java.io.File(context.filesDir, fr.pilmil.esquisse.library.SheetTemplateStore.DIRECTORY),
        )
    }
    var templates by remember { mutableStateOf<List<fr.pilmil.esquisse.library.SheetTemplate>>(emptyList()) }
    var thumbVersion by remember { mutableIntStateOf(0) }
    var trash by remember { mutableStateOf<List<TrashEntry>>(emptyList()) }
    var onboardingState by remember { mutableStateOf(OnboardingState(step = OnboardingStep.COMPLETED)) }
    var splashVisible by rememberSaveable(showOpeningVeil) { mutableStateOf(showOpeningVeil) }
    var initialCanvasReady by rememberSaveable { mutableStateOf(false) }
    var exitingToGalleryVeil by remember { mutableStateOf(false) }
    var showArtistIdentityDialog by rememberSaveable { mutableStateOf(false) }
    var showVerifyArtworkDialog by rememberSaveable { mutableStateOf(false) }

    val defaultCarnetName = context.getString(R.string.carnet_default_title, 1)
    val defaultFeuilletName = context.getString(R.string.feuillet_default_title, 1)
    val copySuffix = context.getString(R.string.copy_suffix)

    suspend fun reloadLibrary() {
        val (loadedCarnets, loadedPins) = withContext(Dispatchers.IO) {
            val list = repository.listCarnets()
            list to repository.readPinnedByCarnet(list)
        }
        carnets = loadedCarnets
        pinnedByCarnet = loadedPins
        trash = withContext(Dispatchers.IO) { repository.listTrash() }
        templates = withContext(Dispatchers.IO) { templateStore.list() }
    }

    fun trashAction(action: () -> Boolean) {
        scope.launch {
            val ok = withContext(Dispatchers.IO) { runCatching(action).getOrDefault(false) }
            if (!ok) Toast.makeText(context, R.string.msg_action_failed, Toast.LENGTH_SHORT).show()
            reloadLibrary()
        }
    }

    LaunchedEffect(prefsOrNull) {
        val prefs = prefsOrNull ?: return@LaunchedEffect
        if (route != null) {
            if (carnets.isEmpty()) reloadLibrary()
            return@LaunchedEffect
        }

        var demoCarnetId: String? = null
        val (initialData, initialPins) = withContext(Dispatchers.IO) {
            val existing = repository.listCarnets()
            val triple = if (launchNewSketch) {
                val carnet = existing.firstOrNull() ?: repository.createCarnet(defaultCarnetName)
                val sheet = repository.createFeuillet(
                    carnetId = carnet.meta.id,
                    title = context.getString(R.string.feuillet_default_title, carnet.feuillets.size + 1),
                    widthPx = defaultPortraitSize.first,
                    heightPx = defaultPortraitSize.second,
                )!!
                Triple(repository.listCarnets(), sheet, AppRoute.CANVAS)
            } else if (!prefs.onboardingCompleted) {
                val first = repository.ensureInitialFeuillet(
                    defaultCarnetTitle = if (existing.isEmpty()) context.getString(R.string.demo_carnet_title) else defaultCarnetName,
                    defaultFeuilletTitle = defaultFeuilletName,
                    widthPx = defaultPortraitSize.first,
                    heightPx = defaultPortraitSize.second,
                )
                if (existing.isEmpty()) {
                    // L'accueil fait dessiner sur cette feuille vierge ; l'exemple la rejoint dans la galerie.
                    repository.setActiveFeuillet(first.carnetId, first.meta.id)
                    demoCarnetId = first.carnetId
                }
                Triple(repository.listCarnets(), first, AppRoute.WELCOME)
            } else {
                // Démarrage à froid : toujours l'accueil (galerie). Reprendre la dernière feuille
                // n'a lieu qu'après un arrêt du système, via la route sauvegardée (rememberSaveable).
                Triple(existing, null, AppRoute.GALLERY)
            }
            triple to repository.readPinnedByCarnet(triple.first)
        }

        carnets = initialData.first
        pinnedByCarnet = initialPins
        val targetSheet = initialData.second
        if (targetSheet != null) {
            activeCarnetId = targetSheet.carnetId
            activeFeuilletId = targetSheet.meta.id
            if (initialData.third == AppRoute.CANVAS) {
                prefsStore.setLastOpenedFeuillet(targetSheet.carnetId, targetSheet.meta.id)
            }
        } else {
            // La galerie s'ouvre sur le dernier carnet utilisé, s'il existe encore.
            activeCarnetId = carnets.firstOrNull { it.meta.id == prefs.lastCarnetId }?.meta?.id
                ?: carnets.firstOrNull()?.meta?.id
                ?: ""
        }
        onboardingState = if (!prefs.onboardingCompleted && !launchNewSketch) {
            OnboardingState(
                step = OnboardingStep.WELCOME,
                handedness = prefs.handedness,
                inputProfile = prefs.inputProfile,
            )
        } else {
            OnboardingState(
                step = OnboardingStep.COMPLETED,
                handedness = prefs.handedness,
                inputProfile = prefs.inputProfile,
            )
        }
        route = initialData.third
        demoCarnetId?.let { carnetId ->
            scope.launch {
                withContext(Dispatchers.IO) {
                    runCatching {
                        fr.pilmil.esquisse.export.DemoFeuilletCreator.addDemo(
                            repository = repository,
                            writer = fr.pilmil.esquisse.export.HeadlessDemoWriter(),
                            carnetId = carnetId,
                            feuilletTitle = context.getString(R.string.demo_feuillet_title),
                            layerColorsName = context.getString(R.string.demo_layer_colors),
                            layerSketchName = context.getString(R.string.demo_layer_sketch),
                            layerInkName = context.getString(R.string.demo_layer_ink),
                            widthPx = defaultPortraitSize.first,
                            heightPx = defaultPortraitSize.second,
                        )
                    }
                }
                reloadLibrary()
            }
        }
    }

    LaunchedEffect(externalImageUri, route) {
        val uri = externalImageUri ?: return@LaunchedEffect
        if (route == null) return@LaunchedEffect
        // Consommée avant l'import, qui sort de cet effet : changer d'écran ou recréer l'activité ne le relance pas.
        onExternalImageConsumed()
        val importTitle = context.getString(R.string.external_import_title)
        val carnetId = activeCarnetId
        scope.launch {
            val imported = withContext(Dispatchers.IO) {
                runCatching {
                    fr.pilmil.esquisse.export.ExternalImageImporter.importIntoNewFeuillet(
                        context = context,
                        repository = repository,
                        memoryBudget = memoryBudget,
                        uri = uri,
                        defaultCarnetTitle = defaultCarnetName,
                        importTitle = importTitle,
                        preferredCarnetId = carnetId,
                    )
                }.getOrNull()
            }
            reloadLibrary()
            if (imported == null) {
                Toast.makeText(context, R.string.journal_import_error_title, Toast.LENGTH_LONG).show()
                return@launch
            }
            activeCarnetId = imported.carnetId
            activeFeuilletId = imported.meta.id
            activePromptBanner = null
            prefsStore.setLastOpenedFeuillet(imported.carnetId, imported.meta.id)
            route = AppRoute.CANVAS
        }
    }

    val prefs = prefsOrNull
    val currentRoute = route

    val hostView = LocalView.current

    LaunchedEffect(Unit) {
        val startedAtMs = android.os.SystemClock.elapsedRealtime()
        snapshotFlow { prefsOrNull to route }.first { (p, r) -> p != null && r != null }
        if (route == AppRoute.CANVAS && !initialCanvasReady) {
            withTimeoutOrNull(900L) {
                snapshotFlow { initialCanvasReady }.first { it }
            }
            onInitialScreenReady()
        } else {
            // Attend la fin complète de la 1re image de l'écran cible avant de lancer le fondu du splash.
            withFrameNanos { }
            hostView.post { onInitialScreenReady() }
        }
        if (splashVisible) {
            val elapsed = android.os.SystemClock.elapsedRealtime() - startedAtMs
            val remaining = (260L - elapsed).coerceAtLeast(0L)
            if (remaining > 0L) delay(remaining)
            splashVisible = false
        }
    }

    val splashCovers = splashVisible || externalSplashActive

    // Icônes de la barre d'état : sombres sur les écrans clairs (accueil, galerie, voile), claires sur la toile.
    SideEffect {
        val window = (hostView.context as? android.app.Activity)?.window ?: return@SideEffect
        WindowCompat.getInsetsController(window, hostView).isAppearanceLightStatusBars =
            splashCovers || exitingToGalleryVeil || currentRoute != AppRoute.CANVAS
    }

    fun openFeuillet(feuillet: FeuilletEntry, promptBanner: String? = null) {
        activeCarnetId = feuillet.carnetId
        activeFeuilletId = feuillet.meta.id
        activePromptBanner = promptBanner
        route = AppRoute.CANVAS
        scope.launch {
            withContext(Dispatchers.IO) {
                repository.markFeuilletOpened(feuillet.carnetId, feuillet.meta.id)
            }
            prefsStore.setLastOpenedFeuillet(feuillet.carnetId, feuillet.meta.id)
            reloadLibrary()
        }
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(EsquisseColors.StationeryBg),
    ) {
        if (prefs != null && currentRoute != null) {
            when (currentRoute) {
        AppRoute.WELCOME -> {
            EsquisseStationeryTheme {
                WelcomeOnboardingScreen(
                    inputProfile = onboardingState.inputProfile,
                    onSelectInputProfile = { profile ->
                        onboardingState = onboardingState.updatePreferences(inputProfile = profile)
                    },
                    onStart = {
                        val chosen = onboardingState
                        onboardingState = chosen.startSandbox()
                        scope.launch {
                            prefsStore.setOnboardingResult(
                                completed = false,
                                handedness = chosen.handedness,
                                inputProfile = chosen.inputProfile,
                            )
                            val sheet = withContext(Dispatchers.IO) {
                                repository.findFeuillet(activeCarnetId, activeFeuilletId)
                                    ?: repository.ensureInitialFeuillet(
                                        defaultCarnetTitle = defaultCarnetName,
                                        defaultFeuilletTitle = defaultFeuilletName,
                                        widthPx = defaultPortraitSize.first,
                                        heightPx = defaultPortraitSize.second,
                                    )
                            }
                            openFeuillet(sheet)
                        }
                    },
                    onSkip = {
                        val skipped = onboardingState.skipWelcome()
                        onboardingState = skipped
                        scope.launch {
                            prefsStore.setOnboardingResult(
                                completed = true,
                                handedness = skipped.handedness,
                                inputProfile = skipped.inputProfile,
                            )
                            val sheet = withContext(Dispatchers.IO) {
                                repository.findFeuillet(activeCarnetId, activeFeuilletId)
                                    ?: repository.ensureInitialFeuillet(
                                        defaultCarnetTitle = defaultCarnetName,
                                        defaultFeuilletTitle = defaultFeuilletName,
                                        widthPx = defaultPortraitSize.first,
                                        heightPx = defaultPortraitSize.second,
                                    )
                            }
                            openFeuillet(sheet)
                        }
                    },
                )
            }
        }

        AppRoute.GALLERY -> {
            EsquisseStationeryTheme {
                GalleryScreen(
                carnets = carnets,
                selectedCarnetId = activeCarnetId,
                pinnedByCarnet = pinnedByCarnet,
                templates = templates,
                onCreateFromTemplate = { carnetId, template ->
                    scope.launch {
                        val sheet = withContext(Dispatchers.IO) {
                            val existingCount = repository.listFeuillets(carnetId).size
                            repository.createFeuilletFromTemplate(
                                carnetId = carnetId,
                                template = template,
                                title = context.getString(R.string.feuillet_default_title, existingCount + 1),
                            )
                        }
                        reloadLibrary()
                        if (sheet != null) openFeuillet(sheet)
                    }
                },
                onDeleteTemplate = { templateId ->
                    scope.launch {
                        withContext(Dispatchers.IO) { templateStore.delete(templateId) }
                        templates = withContext(Dispatchers.IO) { templateStore.list() }
                    }
                },
                thumbVersion = thumbVersion,
                onThumbnailGenerated = { thumbVersion++ },
                onSelectCarnet = { id -> activeCarnetId = id },
                onResumeCarnet = { carnetId ->
                    scope.launch {
                        val sheet = sheetOps.activeSheet(carnetId)
                        if (sheet != null) openFeuillet(sheet)
                    }
                },
                onOpenFeuillet = { feuillet -> openFeuillet(feuillet) },
                onCreateQuickFeuillet = { carnetId, w, h ->
                    scope.launch {
                        val sheet = withContext(Dispatchers.IO) {
                            val existingCount = repository.listFeuillets(carnetId).size
                            repository.createFeuillet(
                                carnetId = carnetId,
                                title = context.getString(R.string.feuillet_default_title, existingCount + 1),
                                paperColorArgb = PaperTint.DEFAULT.argb,
                                gridType = GridType.NONE,
                                widthPx = w,
                                heightPx = h,
                            )
                        }
                        reloadLibrary()
                        if (sheet != null) openFeuillet(sheet)
                    }
                },
                onCreateCustomFeuillet = { carnetId, title, paperArgb, gridType, w, h, physicalPaper, isVector ->
                    scope.launch {
                        val sheet = if (isVector) {
                            sheetOps.createVectorFeuillet(
                                carnetId = carnetId,
                                title = title,
                                paperColorArgb = paperArgb,
                                gridType = gridType,
                                widthPx = w,
                                heightPx = h,
                                physicalPaper = physicalPaper,
                            )
                        } else {
                            withContext(Dispatchers.IO) {
                                repository.createFeuillet(
                                    carnetId = carnetId,
                                    title = title,
                                    paperColorArgb = paperArgb,
                                    gridType = gridType,
                                    widthPx = w,
                                    heightPx = h,
                                    physicalPaper = physicalPaper,
                                )
                            }
                        }
                        reloadLibrary()
                        if (sheet != null) openFeuillet(sheet)
                    }
                },
                onRenameFeuillet = { carnetId, feuilletId, newTitle ->
                    scope.launch {
                        withContext(Dispatchers.IO) {
                            repository.renameFeuillet(carnetId, feuilletId, newTitle)
                        }
                        reloadLibrary()
                    }
                },
                onUpdateFeuilletStyle = { carnetId, feuilletId, paperArgb, gridType ->
                    scope.launch {
                        withContext(Dispatchers.IO) {
                            repository.updateFeuilletStyle(carnetId, feuilletId, paperArgb, gridType)
                        }
                        reloadLibrary()
                    }
                },
                onDuplicateFeuillet = { carnetId, feuilletId ->
                    scope.launch {
                        withContext(Dispatchers.IO) {
                            repository.duplicateFeuillet(carnetId, feuilletId, copySuffix)
                        }
                        reloadLibrary()
                    }
                },
                onDeleteFeuillet = { carnetId, feuilletId ->
                    scope.launch {
                        val dependents = withContext(Dispatchers.IO) {
                            repository.feuilletDependents(carnetId, feuilletId)
                                .also { if (it.isEmpty()) repository.trashFeuillet(carnetId, feuilletId) }
                        }
                        if (dependents.isNotEmpty()) {
                            val titles = dependents.joinToString { it.meta.title }
                            Toast.makeText(context, context.getString(R.string.sheet_link_delete_refused, titles), Toast.LENGTH_LONG)
                                .show()
                        }
                        reloadLibrary()
                    }
                },
                onCreateCarnet = { title, coverColorArgb ->
                    scope.launch {
                        val created = withContext(Dispatchers.IO) {
                            repository.createCarnet(title, coverColorArgb)
                        }
                        activeCarnetId = created.meta.id
                        reloadLibrary()
                    }
                },
                onRenameCarnet = { carnetId, newTitle ->
                    scope.launch {
                        withContext(Dispatchers.IO) {
                            repository.renameCarnet(carnetId, newTitle)
                        }
                        reloadLibrary()
                    }
                },
                onDuplicateCarnet = { carnetId ->
                    scope.launch {
                        val dup = withContext(Dispatchers.IO) {
                            repository.duplicateCarnet(carnetId, copySuffix)
                        }
                        reloadLibrary()
                        if (dup != null) activeCarnetId = dup.meta.id
                    }
                },
                onDeleteCarnet = { carnetId ->
                    scope.launch {
                        withContext(Dispatchers.IO) {
                            repository.trashCarnet(carnetId)
                        }
                        reloadLibrary()
                        if (activeCarnetId == carnetId) {
                            activeCarnetId = carnets.firstOrNull()?.meta?.id ?: ""
                        }
                    }
                },
                onMeasureCarnetBytes = { carnet ->
                    withContext(Dispatchers.IO) {
                        backupVault.measureCarnetBytes(carnet.dir)
                    }
                },
                onBackupCarnet = { carnet, uri, passphrase ->
                    val openOnCanvas = currentRoute == AppRoute.CANVAS && activeCarnetId == carnet.meta.id
                    try {
                        withContext(Dispatchers.IO) {
                            val out = context.contentResolver.openOutputStream(uri)
                                ?: throw CarnetBackupException.IoFailureException("Flux de sortie indisponible")
                            out.use { stream ->
                                backupVault.exportCarnetToStream(
                                    carnetDir = carnet.dir,
                                    passphrase = passphrase,
                                    output = stream,
                                    isCarnetOpenOnCanvas = openOnCanvas,
                                )
                            }
                        }
                        Result.success(Unit)
                    } catch (e: Throwable) {
                        passphrase.fill('\u0000')
                        withContext(Dispatchers.IO) {
                            runCatching {
                                DocumentsContract.deleteDocument(context.contentResolver, uri)
                            }
                        }
                        Result.failure(e)
                    }
                },
                onRestoreCarnet = { uri, passphrase ->
                    val restoredSuffix = context.getString(R.string.restored_suffix)
                    try {
                        val restored = withContext(Dispatchers.IO) {
                            val input = context.contentResolver.openInputStream(uri)
                                ?: throw CarnetBackupException.IoFailureException("Flux d’entrée indisponible")
                            input.use { stream ->
                                backupVault.restoreCarnetFromStream(
                                    input = stream,
                                    passphrase = passphrase,
                                    restoredSuffix = restoredSuffix,
                                )
                            }
                        }
                        reloadLibrary()
                        activeCarnetId = restored.meta.id
                        Result.success(restored)
                    } catch (e: Throwable) {
                        passphrase.fill('\u0000')
                        Result.failure(e)
                    }
                },
                onImportEditablePng = { carnetId, uri ->
                    runCatching {
                        withContext(Dispatchers.IO) {
                            checkNotNull(context.contentResolver.openInputStream(uri)).buffered().use { input ->
                                fr.pilmil.esquisse.export.EditablePng.restore(input, repository, carnetId, context.cacheDir)
                            }
                        }
                        reloadLibrary()
                        activeCarnetId = carnetId
                    }.isSuccess
                },
                onExportEditablePng = { sheet, uri ->
                    runCatching {
                        withContext(Dispatchers.IO) {
                            val palettes = java.io.File(context.filesDir, "palettes.json")
                            val staged = java.io.File.createTempFile("esquisse-export", ".png", context.cacheDir)
                            try {
                                staged.outputStream().buffered().use {
                                    fr.pilmil.esquisse.export.EditablePng.export(sheet, palettes, context.cacheDir, it)
                                }
                                checkNotNull(context.contentResolver.openOutputStream(uri)).use { output ->
                                    staged.inputStream().use { it.copyTo(output) }
                                }
                            } finally {
                                staged.delete()
                            }
                        }
                    }.isSuccess
                },
                onImportJournal = { carnetId, uri ->
                    val suffix = context.getString(R.string.journal_import_suffix)
                    try {
                        val sheet = withContext(Dispatchers.IO) {
                            val input = context.contentResolver.openInputStream(uri)
                                ?: throw JournalArchiveException(
                                    JournalArchiveException.Reason.IO,
                                    "Flux d’entrée indisponible",
                                )
                            input.use { stream -> sheetOps.importJournalArchive(carnetId, stream, suffix) }
                        }
                        reloadLibrary()
                        activeCarnetId = carnetId
                        Result.success(sheet)
                    } catch (e: Throwable) {
                        Result.failure(e)
                    }
                },
                onOpenWithPrompt = { carnetId, promptText, w, h ->
                    scope.launch {
                        val sheet = withContext(Dispatchers.IO) {
                            val existingCount = repository.listFeuillets(carnetId).size
                            repository.createFeuillet(
                                carnetId = carnetId,
                                title = context.getString(R.string.feuillet_default_title, existingCount + 1),
                                paperColorArgb = PaperTint.DEFAULT.argb,
                                gridType = GridType.NONE,
                                widthPx = w,
                                heightPx = h,
                            )
                        }
                        reloadLibrary()
                        if (sheet != null) openFeuillet(sheet, promptBanner = promptText)
                    }
                },
                onExportCarnetPdf = { carnet, uri ->
                    withContext(Dispatchers.IO) {
                        val bands = HeadlessSheetBands.orderedSheets(repository, carnet.meta.id).map { sheet ->
                            HeadlessSheetBands(sheet).let { PdfSheetInput(sheet.meta.title, it, sheet.meta.physicalPaper) }
                        }.filter { it.source.width > 0 }
                        runCatching { PdfNotebookExporter().exportToUri(context, uri, carnet.meta.title, bands) }.isSuccess
                    }
                },
                onCreateIllustration = { carnetId, w, h ->
                    scope.launch {
                        val sheet = withContext(Dispatchers.IO) {
                            val existingCount = repository.listFeuillets(carnetId).size
                            repository.createFeuillet(
                                carnetId = carnetId,
                                title = context.getString(R.string.illustration_default_title, existingCount + 1),
                                paperColorArgb = PaperTint.DEFAULT.argb,
                                gridType = GridType.NONE,
                                widthPx = w,
                                heightPx = h,
                            )
                        }
                        // Enregistré avant l'ouverture : l'écran de dessin lit le mode dans la fiche du feuillet.
                        if (sheet != null) sheetOps.saveWorkspaceMode(sheet, WorkspaceMode.ATELIER)
                        reloadLibrary()
                        if (sheet != null) openFeuillet(sheet)
                    }
                },
                onImportPdf = { request, isCancelled, onProgress ->
                    val outcome = sheetOps.importPdf(
                        context = context,
                        uri = request.uri,
                        title = request.title,
                        carnetId = request.carnetId,
                        firstPage = request.firstPage,
                        isCancelled = isCancelled,
                        onProgress = onProgress,
                    )
                    reloadLibrary()
                    outcome
                },
                capabilities = capabilities,
                onSetSheetSort = { carnetId, sort ->
                    scope.launch {
                        withContext(Dispatchers.IO) {
                            if (sort == SheetSort.MANUAL) {
                                val c = repository.readCarnetMeta(java.io.File(repository.carnetsRoot, carnetId))
                                // Premier passage en ordre manuel : on part de l'ordre affiché jusqu'ici.
                                val base = c.sheetOrder.ifEmpty {
                                    SheetOrganizer.order(repository.listFeuillets(carnetId), c.sheetSort).map { it.meta.id }
                                }
                                repository.setSheetOrder(carnetId, base)
                            } else {
                                repository.setSheetSort(carnetId, sort)
                            }
                        }
                        reloadLibrary()
                    }
                },
                onSetSheetOrder = { carnetId, order ->
                    scope.launch {
                        withContext(Dispatchers.IO) { repository.setSheetOrder(carnetId, order) }
                        reloadLibrary()
                    }
                },
                trash = trash,
                onOpenTrash = { scope.launch { reloadLibrary() } },
                onRestoreTrash = { id ->
                    val suffix = context.getString(R.string.restored_suffix)
                    trashAction { repository.restoreTrash(id, suffix) }
                },
                onDeleteTrash = { id -> trashAction { repository.deleteTrash(id) } },
                onEmptyTrash = { trashAction { repository.emptyTrash() } },
                onSetSheetPinned = { carnetId, feuilletId, pinned ->
                    scope.launch {
                        val updatedPins = withContext(Dispatchers.IO) {
                            runCatching { repository.setFeuilletPinned(carnetId, feuilletId, pinned) }.getOrNull()
                        }
                        if (updatedPins != null) {
                            pinnedByCarnet = pinnedByCarnet + (carnetId to updatedPins)
                        } else {
                            Toast.makeText(context, R.string.msg_action_failed, Toast.LENGTH_SHORT).show()
                        }
                    }
                },
                onOpenArtistIdentity = { showArtistIdentityDialog = true },
                onOpenVerifyArtwork = { showVerifyArtworkDialog = true },
                )
            }
        }

        AppRoute.CANVAS -> {
            val activeFeuillet = remember(carnets, activeCarnetId, activeFeuilletId) {
                sheetForCanvas(repository, carnets, activeCarnetId, activeFeuilletId)
            }
            if (activeFeuillet == null) {
                route = AppRoute.GALLERY
                return
            }
            // Le feuillet demandé a disparu (variante supprimée) : le repli du carnet devient le feuillet courant.
            LaunchedEffect(activeFeuillet.meta.id) {
                if (activeFeuilletId != activeFeuillet.meta.id) {
                    activeFeuilletId = activeFeuillet.meta.id
                    sheetOps.setActiveSheet(activeFeuillet)
                    prefsStore.setLastOpenedFeuillet(activeFeuillet.carnetId, activeFeuillet.meta.id)
                }
            }

            key(activeFeuillet.dir.absolutePath) {
            SketchScreen(
                feuillet = activeFeuillet,
                preferences = prefs,
                onboardingState = onboardingState,
                initialPromptBanner = activePromptBanner,
                sheetOps = sheetOps,
                carnetTitle = carnets.firstOrNull { it.meta.id == activeCarnetId }?.meta?.title ?: "",
                appSplashVisible = splashCovers,
                onFirstFrameRendered = { initialCanvasReady = true },
                onStartExitToGallery = { exitingToGalleryVeil = true },
                callbacks = SketchCallbacks(
                    onBackToGallery = { thumbBitmap ->
                        route = AppRoute.GALLERY
                        scope.launch {
                            withFrameNanos { }
                            exitingToGalleryVeil = false
                        }
                        if (thumbBitmap != null) {
                            scope.launch {
                                withContext(Dispatchers.IO) {
                                    ThumbnailService.saveThumbnailBitmap(
                                        activeFeuillet.thumbFile,
                                        thumbBitmap,
                                    )
                                    thumbBitmap.recycle()
                                }
                                thumbVersion++
                                reloadLibrary()
                            }
                        } else {
                            scope.launch { reloadLibrary() }
                        }
                    },
                    onCanvasCreated = onCanvasCreated,
                    onGestureEvent = { event ->
                        onboardingState = onboardingState.onGestureEvent(event)
                    },
                    onStylusAutoDetected = {
                        scope.launch { prefsStore.markStylusAutoDetected() }
                    },
                    onToggleStylusOnly = { enabled ->
                        scope.launch { prefsStore.setStylusOnlyMode(enabled) }
                    },
                    onPalmThresholdChange = { mm ->
                        scope.launch { prefsStore.setPalmThresholdMm(mm) }
                    },
                    onChangeHandedness = { hand ->
                        scope.launch { prefsStore.setHandedness(hand) }
                    },
                    onCommitColor = { argb ->
                        scope.launch { prefsStore.pushRecentColor(argb) }
                    },
                    onFinishSandbox = {
                        val wasReplay = onboardingState.replayMode
                        onboardingState = onboardingState.finishSandbox()
                        if (wasReplay) {
                            scope.launch {
                                prefsStore.setOnboardingResult(
                                    completed = true,
                                    handedness = prefs.handedness,
                                    inputProfile = prefs.inputProfile,
                                )
                            }
                        }
                    },
                    onChooseBlankSheet = {
                        val done = onboardingState.chooseBlankSheet()
                        onboardingState = done
                        scope.launch {
                            prefsStore.setOnboardingResult(
                                completed = true,
                                handedness = prefs.handedness,
                                inputProfile = prefs.inputProfile,
                            )
                        }
                    },
                    onChooseIcebreaker = {
                        val done = onboardingState.chooseIcebreaker()
                        onboardingState = done
                        scope.launch {
                            prefsStore.setOnboardingResult(
                                completed = true,
                                handedness = prefs.handedness,
                                inputProfile = prefs.inputProfile,
                            )
                        }
                    },
                    onDismissIcebreaker = {
                        onboardingState = onboardingState.dismissIcebreaker()
                    },
                    onReplayGestures = {
                        onboardingState = onboardingState.replayGestures()
                    },
                    onOpenFeuillet = { sheet ->
                        scope.launch {
                            reloadLibrary()
                            openFeuillet(sheet)
                        }
                    },
                    onStringPullChange = { dp -> scope.launch { prefsStore.setStringPullDp(dp) } },
                    onQuickShapeChange = { on -> scope.launch { prefsStore.setQuickShape(on) } },
                    onToggleFavoriteBrush = { key -> scope.launch { prefsStore.toggleFavoriteBrush(key) } },
                    onRecordRecentBrush = { key -> scope.launch { prefsStore.recordRecentBrush(key) } },
                    onStabilizationChange = { pct -> scope.launch { prefsStore.setStabilizationPct(pct) } },
                    onQuickPinchResetChange = { on -> scope.launch { prefsStore.setQuickPinchReset(on) } },
                    onShadingModeChange = { on -> scope.launch { prefsStore.setShadingMode(on) } },
                    onShadingAngleChange = { deg -> scope.launch { prefsStore.setShadingAngleDeg(deg) } },
                    onPressureCurveChange = { c -> scope.launch { prefsStore.setPressureCurve(c) } },
                    onGestureProfilesChange = { p -> scope.launch { prefsStore.setGestureProfiles(p) } },
                    onQuickMenuSlotsChange = { slots -> scope.launch { prefsStore.setQuickMenuSlots(slots) } },
                    onQuickMenuTipChange = { enabled -> scope.launch { prefsStore.setQuickMenuTipEnabled(enabled) } },
                    onMarkTipSeen = { tip -> scope.launch { prefsStore.markTipSeen(tip) } },
                    onResetTips = { scope.launch { prefsStore.resetTips() } },
                    onSliderDockChange = { encoded, hand -> scope.launch { prefsStore.setSliderDock(encoded, hand) } },
                    onQuickGestureChange = { g, a -> scope.launch { prefsStore.setQuickGesture(g, a) } },
                    onColorDropToleranceChange = { tol -> scope.launch { prefsStore.setColorDropTolerance(tol) } },
                    onShowHoverCursorChange = { on -> scope.launch { prefsStore.setShowHoverCursor(on) } },
                    onSizePresetsChange = { presets -> scope.launch { prefsStore.setSizePresets(presets) } },
                    onFeuilletStyleChanged = { paperArgb, grid ->
                        scope.launch {
                            withContext(Dispatchers.IO) {
                                repository.updateFeuilletStyle(activeCarnetId, activeFeuilletId, paperArgb, grid)
                            }
                        }
                    },
                    onBrushSizeChange = { brushId, sizePx ->
                        scope.launch { prefsStore.setBrushSize(brushId, sizePx) }
                    },
                    onBrushOpacityChange = { brushId, opacity ->
                        scope.launch { prefsStore.setBrushOpacity(brushId, opacity) }
                    },
                    onActiveToolChange = { brushId, eraser ->
                        scope.launch { prefsStore.setActiveTool(brushId, eraser) }
                    },
                    onBrushAdjustmentChange = { brushId, adjustment ->
                        scope.launch { prefsStore.setBrushAdjustment(brushId, adjustment) }
                    },
                    onEraserVariantChange = { variantId ->
                        scope.launch { prefsStore.setEraserVariant(variantId) }
                    },
                    onOpenArtistIdentity = { showArtistIdentityDialog = true },
                    onOpenVerifyArtwork = { showVerifyArtworkDialog = true },
                ),
            )
            }
        }
        }
        }

        if (showArtistIdentityDialog || showVerifyArtworkDialog) {
            val hostDialog: @Composable (@Composable () -> Unit) -> Unit = { content ->
                if (currentRoute == AppRoute.CANVAS) {
                    EsquisseStudioTheme(content = content)
                } else {
                    EsquisseStationeryTheme(content = content)
                }
            }
            hostDialog {
                if (showArtistIdentityDialog) {
                    ArtistIdentityDialog(onDismiss = { showArtistIdentityDialog = false })
                }
                if (showVerifyArtworkDialog) {
                    VerifyArtworkDialog(onDismiss = { showVerifyArtworkDialog = false })
                }
            }
        }

        RouteTransitionVeil(visible = exitingToGalleryVeil)
        if (showOpeningVeil) {
            AppOpeningVeil(visible = splashVisible)
        }
    }
}

/**
 * Feuillet à afficher sur la toile : celui demandé ; s'il a disparu (variante supprimée), celui que le carnet
 * rouvre, c'est-à-dire le dernier ouvert ou adopté, avec repli vers l'original. Rien : retour à la galerie.
 */
internal fun sheetForCanvas(
    repository: LibraryRepository,
    carnets: List<CarnetEntry>,
    carnetId: String,
    feuilletId: String,
): FeuilletEntry? =
    carnets.firstOrNull { it.meta.id == carnetId }?.feuillets?.firstOrNull { it.meta.id == feuilletId && it.dir.isDirectory }
        ?: repository.findFeuillet(carnetId, feuilletId)
        ?: carnetId.takeIf { it.isNotBlank() }?.let(repository::activeFeuillet)
