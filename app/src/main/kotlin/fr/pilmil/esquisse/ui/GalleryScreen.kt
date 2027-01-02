package fr.pilmil.esquisse.ui

import androidx.compose.ui.semantics.selected
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.ui.semantics.heading
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.gestures.detectDragGesturesAfterLongPress
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.KeyboardArrowDown
import androidx.compose.material.icons.filled.KeyboardArrowUp
import androidx.compose.material.icons.filled.MoreVert
import androidx.compose.material.icons.filled.Search
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.PathBuilder
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringArrayResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import androidx.compose.ui.zIndex
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierCapabilities
import fr.pilmil.esquisse.atelier.HighDefPreset
import fr.pilmil.esquisse.backup.CarnetBackupException
import fr.pilmil.esquisse.backup.CarnetBackupVault
import fr.pilmil.esquisse.backup.journalArchiveErrorRes
import fr.pilmil.esquisse.engine.CanvasFormats
import fr.pilmil.esquisse.engine.PaperFormat
import fr.pilmil.esquisse.engine.DeviceProfile
import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.library.CarnetEntry
import fr.pilmil.esquisse.library.CarnetMeta
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.FeuilletSearchResult
import fr.pilmil.esquisse.library.GridType
import fr.pilmil.esquisse.library.PaperTint
import fr.pilmil.esquisse.library.SheetOrganizer
import fr.pilmil.esquisse.library.SheetSort
import fr.pilmil.esquisse.library.ThumbnailService
import fr.pilmil.esquisse.library.searchFeuillets
import fr.pilmil.esquisse.prompts.PromptRoller
import java.io.File
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.math.roundToInt
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.Date
import java.text.DateFormat
import fr.pilmil.esquisse.library.TrashKind
import fr.pilmil.esquisse.library.TrashEntry
import androidx.compose.ui.window.DialogProperties
import androidx.compose.ui.window.Dialog
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.material3.HorizontalDivider

@OptIn(ExperimentalFoundationApi::class)
@Composable
fun GalleryScreen(
    carnets: List<CarnetEntry>,
    selectedCarnetId: String,
    thumbVersion: Int,
    pinnedByCarnet: Map<String, Set<String>> = emptyMap(),
    templates: List<fr.pilmil.esquisse.library.SheetTemplate> = emptyList(),
    onCreateFromTemplate: (carnetId: String, fr.pilmil.esquisse.library.SheetTemplate) -> Unit = { _, _ -> },
    onDeleteTemplate: (String) -> Unit = {},
    onThumbnailGenerated: () -> Unit = {},
    onSelectCarnet: (String) -> Unit,
    /** Second appui sur le carnet déjà choisi : rouvrir son feuillet actif (dernier ouvert, repli vers l'original). */
    onResumeCarnet: (String) -> Unit = {},
    onOpenFeuillet: (FeuilletEntry) -> Unit,
    onCreateQuickFeuillet: (carnetId: String, widthPx: Int, heightPx: Int) -> Unit,
    onCreateCustomFeuillet: (
        carnetId: String,
        title: String,
        paperColorArgb: Int,
        gridType: GridType,
        widthPx: Int,
        heightPx: Int,
        physicalPaper: PaperFormat?,
        isVector: Boolean,
    ) -> Unit,
    onRenameFeuillet: (carnetId: String, feuilletId: String, newTitle: String) -> Unit,
    onUpdateFeuilletStyle: (
        carnetId: String,
        feuilletId: String,
        paperColorArgb: Int,
        gridType: GridType,
    ) -> Unit,
    onDuplicateFeuillet: (carnetId: String, feuilletId: String) -> Unit,
    onDeleteFeuillet: (carnetId: String, feuilletId: String) -> Unit,
    onCreateCarnet: (title: String, coverColorArgb: Int) -> Unit,
    onRenameCarnet: (carnetId: String, newTitle: String) -> Unit,
    onDuplicateCarnet: (carnetId: String) -> Unit,
    onDeleteCarnet: (carnetId: String) -> Unit,
    onMeasureCarnetBytes: suspend (carnet: CarnetEntry) -> Long,
    onBackupCarnet: suspend (carnet: CarnetEntry, uri: Uri, passphrase: CharArray) -> Result<Unit>,
    onRestoreCarnet: suspend (uri: Uri, passphrase: CharArray) -> Result<CarnetEntry>,
    onImportEditablePng: suspend (String, Uri) -> Boolean = { _, _ -> false },
    onExportEditablePng: suspend (FeuilletEntry, Uri) -> Boolean = { _, _ -> false },
    onImportJournal: suspend (carnetId: String, uri: Uri) -> Result<FeuilletEntry>,
    onOpenWithPrompt: (carnetId: String, promptText: String, widthPx: Int, heightPx: Int) -> Unit,
    onExportCarnetPdf: suspend (carnet: CarnetEntry, uri: Uri) -> Boolean = { _, _ -> false },
    onSetSheetSort: (carnetId: String, sort: SheetSort) -> Unit = { _, _ -> },
    onSetSheetOrder: (carnetId: String, order: List<String>) -> Unit = { _, _ -> },
    onSetSheetPinned: (carnetId: String, feuilletId: String, pinned: Boolean) -> Unit = { _, _, _ -> },
    /** Feuillet ouvert directement dans l'Atelier ; il peut toujours revenir au Carnet. */
    onCreateIllustration: (carnetId: String, widthPx: Int, heightPx: Int) -> Unit = { _, _, _ -> },
    /** Import d'une tranche de PDF ; null retire l'entrée du menu. */
    onImportPdf: PdfImporter? = null,
    /** Ce que l'appareil permet, tenu à jour pendant la première session. */
    capabilities: AtelierCapabilities? = null,
    onOpenArtistIdentity: () -> Unit = {},
    onOpenVerifyArtwork: () -> Unit = {},
    trash: List<TrashEntry> = emptyList(),
    onOpenTrash: () -> Unit = {},
    onRestoreTrash: (entryId: String) -> Unit = {},
    onDeleteTrash: (entryId: String) -> Unit = {},
    onEmptyTrash: () -> Unit = {},
) {
    val context = LocalContext.current
    val window = LocalConfiguration.current
    val shortWindow = window.screenHeightDp < 420
    val compact = window.screenWidthDp < 420 || shortWindow
    // Écran étroit et grands caractères : les libellés longs passent sous les titres ou en description.
    val tight = compact && window.fontScale > 1.3f
    val scope = rememberCoroutineScope()
    val dm = context.resources.displayMetrics
    val budget = rememberSessionBudget(dm.widthPixels, dm.heightPixels)
    val defaultPortraitSize = remember(budget, dm.widthPixels, dm.heightPixels) {
        MemoryBudget.defaultPortraitCanvasSize(budget, dm.widthPixels, dm.heightPixels)
    }

    val activeCarnet = carnets.firstOrNull { it.meta.id == selectedCarnetId } ?: carnets.firstOrNull()
    val activeCarnetId = activeCarnet?.meta?.id ?: ""

    val prompts = stringArrayResource(R.array.creative_prompts).toList()
    val promptRoller = remember(prompts) {
        PromptRoller(prompts)
    }

    var activePrompt by remember { mutableStateOf<String?>(null) }
    var showGuideDialog by rememberSaveable { mutableStateOf(false) }
    var showAboutDialog by remember { mutableStateOf(false) }
    var showNewCarnetDialog by remember { mutableStateOf(false) }
    var showCustomFeuilletDialog by remember { mutableStateOf(false) }
    var showTemplatesDialog by remember { mutableStateOf(false) }
    var carnetToRename by remember { mutableStateOf<CarnetEntry?>(null) }
    var carnetToDelete by remember { mutableStateOf<CarnetEntry?>(null) }
    var feuilletToRename by remember { mutableStateOf<FeuilletEntry?>(null) }
    var feuilletToStyle by remember { mutableStateOf<FeuilletEntry?>(null) }
    var feuilletToDelete by remember { mutableStateOf<FeuilletEntry?>(null) }
    var carnetToBackup by remember { mutableStateOf<CarnetEntry?>(null) }
    var pendingBackupCarnet by remember { mutableStateOf<CarnetEntry?>(null) }
    var pendingBackupPassphrase by remember { mutableStateOf<CharArray?>(null) }
    var pendingRestoreUri by remember { mutableStateOf<Uri?>(null) }
    var vaultProgressMessage by remember { mutableStateOf<String?>(null) }
    var vaultResultDialog by remember { mutableStateOf<Pair<String, String>?>(null) }
    var searchQuery by rememberSaveable { mutableStateOf("") }
    var showTrash by rememberSaveable { mutableStateOf(false) }
    fun openTrash() {
        onOpenTrash()
        showTrash = true
    }
    if (showTrash) {
        TrashDialog(
            entries = trash,
            onRestore = onRestoreTrash,
            onDelete = onDeleteTrash,
            onEmpty = onEmptyTrash,
            onDismiss = { showTrash = false },
        )
    }
    var recipeCarnet by remember { mutableStateOf<CarnetEntry?>(null) }
    recipeCarnet?.let { carnet ->
        NotebookRecipeDialog(carnet, onDismiss = { recipeCarnet = null })
    }
    var pdfCarnet by remember { mutableStateOf<CarnetEntry?>(null) }
    var pdfBusy by remember { mutableStateOf(false) }
    var batchExportCarnet by remember { mutableStateOf<CarnetEntry?>(null) }
    var pendingBatchSheets by remember { mutableStateOf<List<FeuilletEntry>>(emptyList()) }
    var batchBusy by remember { mutableStateOf(false) }
    var batchProgressText by remember { mutableStateOf<String?>(null) }
    val batchCancelled = remember { AtomicBoolean(false) }
    var pendingStorageWarning by remember {
        mutableStateOf<Triple<fr.pilmil.esquisse.export.StorageCheckResult, List<FeuilletEntry>, fr.pilmil.esquisse.export.BatchExportFormat>?>(null)
    }
    var reorderOpen by remember { mutableStateOf(false) }
    var sortMenuOpen by remember { mutableStateOf(false) }
    val msgPdfDone = stringResource(R.string.msg_pdf_done)
    val msgPdfFailed = stringResource(R.string.msg_action_failed)
    val carnetPdfSaver = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/pdf")) { uri ->
        val carnet = pdfCarnet
        pdfCarnet = null
        if (uri != null && carnet != null) {
            pdfBusy = true
            scope.launch {
                val ok = onExportCarnetPdf(carnet, uri)
                if (ok) fr.pilmil.esquisse.feedback.ReviewPrompt.exported(context)
                pdfBusy = false
                vaultResultDialog = carnet.meta.title to (if (ok) msgPdfDone else msgPdfFailed)
            }
        }
    }

    fun finishBatchExport(title: String, summary: fr.pilmil.esquisse.export.BatchExportSummary) {
        if (!summary.cancelled && summary.failedCount == 0 && summary.exportedCount > 0) {
            fr.pilmil.esquisse.feedback.ReviewPrompt.exported(context)
        }
        fr.pilmil.esquisse.export.StoragePreflight.cleanTempFiles(context.cacheDir)
        batchBusy = false
        batchProgressText = null
        batchExportCarnet = null
        val msg = when {
            summary.cancelled -> context.getString(R.string.ux_export_lot_cancelled)
            summary.exportedCount == 0 && summary.failedCount > 0 ->
                context.getString(R.string.ux_export_lot_unavailable)
            summary.failedCount > 0 ->
                context.getString(R.string.ux_export_lot_partial, summary.exportedCount, summary.failedCount)
            else -> context.getString(R.string.ux_export_lot_done, summary.exportedCount)
        }
        vaultResultDialog = title to msg
    }

    val batchPdfSaver = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/pdf")) { uri ->
        val carnet = batchExportCarnet
        val sheets = pendingBatchSheets
        pendingBatchSheets = emptyList()
        if (uri != null && carnet != null && sheets.isNotEmpty()) {
            batchCancelled.set(false)
            batchBusy = true
            scope.launch {
                val summary = withContext(Dispatchers.IO) {
                    fr.pilmil.esquisse.export.BatchExporter.exportPdf(
                        context = context,
                        uri = uri,
                        title = carnet.meta.title,
                        sheets = sheets,
                        isCancelled = batchCancelled::get,
                        onProgress = { cur, tot ->
                            scope.launch {
                                batchProgressText = context.getString(R.string.ux_export_lot_progress, cur, tot)
                            }
                        },
                    )
                }
                finishBatchExport(carnet.meta.title, summary)
            }
        }
    }

    val batchPngTreePicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { treeUri ->
        val carnet = batchExportCarnet
        val sheets = pendingBatchSheets
        pendingBatchSheets = emptyList()
        if (treeUri != null && carnet != null && sheets.isNotEmpty()) {
            batchCancelled.set(false)
            batchBusy = true
            scope.launch {
                val summary = withContext(Dispatchers.IO) {
                    fr.pilmil.esquisse.export.BatchExporter.exportPngsToTree(
                        context = context,
                        treeUri = treeUri,
                        sheets = sheets,
                        isCancelled = batchCancelled::get,
                        onProgress = { cur, tot ->
                            scope.launch {
                                batchProgressText = context.getString(R.string.ux_export_lot_progress, cur, tot)
                            }
                        },
                    )
                }
                finishBatchExport(carnet.meta.title, summary)
            }
        }
    }

    var pdfImport by remember { mutableStateOf<PdfImportState?>(null) }
    val pdfCancelled = remember { AtomicBoolean(false) }
    fun startPdfImport(request: PdfImportRequest) {
        val importer = onImportPdf ?: return
        pdfCancelled.set(false)
        pdfImport = PdfImportState.Running(request)
        scope.launch {
            val outcome = importer(request, pdfCancelled::get) { done, total ->
                // Thread de travail : l'état est mis à jour sur celui de l'interface.
                scope.launch {
                    if (pdfImport is PdfImportState.Running) pdfImport = PdfImportState.Running(request, done, total)
                }
            }
            pdfImport = PdfImportState.Finished(request, outcome)
            outcome.carnetId?.takeIf { outcome.pages.isNotEmpty() }?.let(onSelectCarnet)
        }
    }
    val openPdfLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) startPdfImport(PdfImportRequest(uri, pdfTitle(context, uri)))
    }

    DisposableEffect(Unit) {
        onDispose {
            pendingBackupPassphrase?.fill('\u0000')
            pendingBackupPassphrase = null
        }
    }

    val failedFeuilletIds = remember { mutableSetOf<String>() }

    // Rendu en arrière-plan des vignettes manquantes (un feuillet à la fois, sans dépasser le budget mémoire)
    LaunchedEffect(activeCarnetId, carnets) {
        val allFeuillets = buildList {
            if (activeCarnet != null) {
                addAll(activeCarnet.feuillets)
            }
            carnets.forEach { carnet ->
                if (carnet.meta.id != activeCarnetId) {
                    addAll(carnet.feuillets)
                }
            }
        }

        val missing = allFeuillets.filter { feuillet ->
            feuillet.meta.id !in failedFeuilletIds && ThumbnailService.isThumbnailMissing(feuillet)
        }

        if (missing.isNotEmpty()) {
            withContext(Dispatchers.IO) {
                for (feuillet in missing) {
                    if (!isActive) break
                    val success = ThumbnailService.generateThumbnailHeadless(feuillet)
                    if (success) {
                        withContext(Dispatchers.Main) {
                            onThumbnailGenerated()
                        }
                    } else {
                        failedFeuilletIds.add(feuillet.meta.id)
                    }
                }
            }
        }
    }

    val createBackupLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.CreateDocument("application/octet-stream"),
    ) { uri ->
        val carnet = pendingBackupCarnet
        val passphrase = pendingBackupPassphrase
        pendingBackupCarnet = null
        pendingBackupPassphrase = null
        if (uri == null || carnet == null || passphrase == null) {
            passphrase?.fill('\u0000')
            return@rememberLauncherForActivityResult
        }
        scope.launch {
            vaultProgressMessage = context.getString(R.string.backup_in_progress)
            val result = onBackupCarnet(carnet, uri, passphrase)
            vaultProgressMessage = null
            vaultResultDialog = result.fold(
                onSuccess = {
                    context.getString(R.string.backup_success_title) to
                        context.getString(R.string.backup_success_message, carnet.meta.title)
                },
                onFailure = { error ->
                    context.getString(R.string.backup_error_title) to
                        mapBackupErrorMessage(context, error, isRestore = false)
                },
            )
        }
    }

    val openRestoreLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument(),
    ) { uri ->
        if (uri != null) {
            pendingRestoreUri = uri
        }
    }

    var editableExport by remember { mutableStateOf<FeuilletEntry?>(null) }
    var editableConfirm by remember { mutableStateOf(false) }
    val saveEditable = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("image/png")) { uri ->
        val sheet = editableExport
        editableExport = null
        if (uri != null && sheet != null) scope.launch {
            vaultProgressMessage = context.getString(R.string.editable_png)
            val ok = onExportEditablePng(sheet, uri)
            vaultProgressMessage = null
            vaultResultDialog = context.getString(R.string.editable_png) to
                context.getString(if (ok) R.string.editable_png_exported else R.string.editable_png_export_error)
        }
    }
    val openEditable = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) scope.launch {
            vaultProgressMessage = context.getString(R.string.editable_png)
            val ok = onImportEditablePng(activeCarnetId, uri)
            vaultProgressMessage = null
            vaultResultDialog = context.getString(R.string.editable_png) to
                context.getString(if (ok) R.string.editable_png_imported else R.string.editable_png_import_error)
        }
    }
    if (editableConfirm) {
        AlertDialog(
            onDismissRequest = { editableConfirm = false },
            title = { Text(stringResource(R.string.editable_png)) },
            text = { Text(stringResource(R.string.editable_png_notice)) },
            confirmButton = {
                TextButton(onClick = {
                    editableConfirm = false
                    saveEditable.launch("${editableExport?.meta?.title ?: "Esquisse"}.png")
                }) { Text(stringResource(R.string.editable_png_save)) }
            },
            dismissButton = {
                TextButton(onClick = { editableConfirm = false }) { Text(stringResource(R.string.action_cancel)) }
            },
            shape = RoundedCornerShape(4.dp),
            tonalElevation = 0.dp,
        )
    }

    val openJournalLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument(),
    ) { uri ->
        if (uri != null) {
            scope.launch {
                vaultProgressMessage = context.getString(R.string.journal_import_in_progress)
                val result = onImportJournal(activeCarnetId, uri)
                vaultProgressMessage = null
                vaultResultDialog = result.fold(
                    onSuccess = { sheet ->
                        context.getString(R.string.journal_import_success_title) to
                            context.getString(R.string.journal_import_success_message, sheet.meta.title)
                    },
                    onFailure = { error ->
                        context.getString(R.string.journal_import_error_title) to
                            context.getString(journalArchiveErrorRes(error))
                    },
                )
            }
        }
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(EsquisseColors.StationeryBg)
            .safeDrawingPadding(),
    ) {
        Column(modifier = Modifier.fillMaxSize()) {
            ReviewInvitation(vaultResultDialog == null)
            // Barre supérieure « Papeterie calme »
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = if (compact) 12.dp else 20.dp, vertical = if (shortWindow) 4.dp else 14.dp),
            ) {
                Column(Modifier.weight(1f, fill = false)) {
                    Text(
                        text = stringResource(R.string.app_name),
                        color = EsquisseColors.StationeryInk,
                        fontFamily = FontFamily.Serif,
                        fontSize = if (compact) 21.sp else 26.sp,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    if (!compact) {
                        Text(
                            text = stringResource(R.string.gallery_subtitle),
                            color = EsquisseColors.StationeryMuted,
                            fontSize = 13.sp,
                        )
                    }
                }

                var showImportMenu by remember { mutableStateOf(false) }
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    IconButton(
                        onClick = { activePrompt = promptRoller.next() },
                        modifier = Modifier.size(48.dp),
                    ) {
                        Icon(
                            imageVector = Icons.Default.Casino,
                            contentDescription = stringResource(R.string.prompt_dice_cd),
                            tint = EsquisseColors.StationeryInk,
                        )
                    }
                    if (tight) {
                        IconButton(onClick = { showGuideDialog = true }, modifier = Modifier.size(48.dp)) {
                            Icon(
                                Icons.AutoMirrored.Filled.HelpOutline,
                                contentDescription = stringResource(R.string.learn_title),
                                tint = EsquisseColors.StationeryInk,
                            )
                        }
                    } else {
                        TextButton(onClick = { showGuideDialog = true }) {
                            Text(
                                text = stringResource(R.string.learn_title),
                                color = EsquisseColors.StationeryInk,
                                maxLines = 1,
                            )
                        }
                    }
                    if (!compact) {
                        TextButton(onClick = ::openTrash, shape = RoundedCornerShape(4.dp)) {
                            Text(stringResource(R.string.ux_corbeille_title), color = EsquisseColors.StationeryInk, maxLines = 1)
                        }
                    }
                    Box {
                        if (compact) {
                            IconButton(onClick = { showImportMenu = true }, modifier = Modifier.size(48.dp)) {
                                Icon(
                                    Icons.Default.FileOpen,
                                    stringResource(R.string.gallery_import_menu),
                                    tint = EsquisseColors.StationeryInk,
                                )
                            }
                        } else {
                            Surface(
                                color = EsquisseColors.StationerySurface,
                                shape = RoundedCornerShape(20.dp),
                                modifier = Modifier
                                    .heightIn(min = 48.dp)
                                    .border(1.dp, EsquisseColors.StationeryBorder, RoundedCornerShape(20.dp))
                                    .clip(RoundedCornerShape(20.dp))
                                    .clickable(role = Role.Button) { showImportMenu = true },
                            ) {
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                                    modifier = Modifier.padding(horizontal = 12.dp),
                                ) {
                                    Icon(
                                        imageVector = Icons.Default.FileOpen,
                                        contentDescription = null,
                                        tint = EsquisseColors.StationeryInk,
                                        modifier = Modifier.size(18.dp),
                                    )
                                    Text(
                                        text = stringResource(R.string.gallery_import_menu),
                                        color = EsquisseColors.StationeryInk,
                                        fontSize = 13.sp,
                                        fontWeight = FontWeight.Medium,
                                    )
                                }
                            }
                        }
                        DropdownMenu(
                            expanded = showImportMenu,
                            onDismissRequest = { showImportMenu = false },
                            containerColor = EsquisseColors.StationeryCard,
                        ) {
                            DropdownMenuItem(
                                text = { Text(stringResource(R.string.action_restore_carnet), color = EsquisseColors.StationeryInk) },
                                onClick = {
                                    showImportMenu = false
                                    openRestoreLauncher.launch(arrayOf("*/*"))
                                },
                            )
                            if (onImportPdf != null) {
                                DropdownMenuItem(
                                    text = { Text(stringResource(R.string.pdf_import_action), color = EsquisseColors.StationeryInk) },
                                    onClick = {
                                        showImportMenu = false
                                        openPdfLauncher.launch(arrayOf("application/pdf"))
                                    },
                                )
                            }
                            DropdownMenuItem(
                                text = { Text(stringResource(R.string.editable_png_open)) },
                                onClick = {
                                    showImportMenu = false
                                    openEditable.launch(arrayOf("image/png"))
                                },
                            )
                            DropdownMenuItem(
                                text = { Text(stringResource(R.string.action_open_journal_archive), color = EsquisseColors.StationeryInk) },
                                onClick = {
                                    showImportMenu = false
                                    openJournalLauncher.launch(arrayOf("*/*"))
                                },
                            )
                            DropdownMenuItem(
                                text = { Text(stringResource(R.string.prov_menu_artist_signature), color = EsquisseColors.StationeryInk) },
                                onClick = {
                                    showImportMenu = false
                                    onOpenArtistIdentity()
                                },
                            )
                            DropdownMenuItem(
                                text = { Text(stringResource(R.string.prov_menu_verify_artwork), color = EsquisseColors.StationeryInk) },
                                onClick = {
                                    showImportMenu = false
                                    onOpenVerifyArtwork()
                                },
                            )
                            if (compact) {
                                HorizontalDivider(thickness = 1.dp, color = EsquisseColors.StationeryBorder)
                                DropdownMenuItem(
                                    text = { Text(stringResource(R.string.ux_corbeille_title), color = EsquisseColors.StationeryInk) },
                                    onClick = {
                                        showImportMenu = false
                                        openTrash()
                                    },
                                )
                            }
                        }
                    }
                    if (compact) {
                        IconButton(onClick = { showNewCarnetDialog = true }, modifier = Modifier.size(48.dp)) {
                            Icon(Icons.Default.Add, stringResource(R.string.carnet_new_button), tint = EsquisseColors.StationeryInk)
                        }
                    } else {
                        Surface(
                            color = EsquisseColors.StationerySurface,
                            shape = RoundedCornerShape(20.dp),
                            modifier = Modifier
                                .heightIn(min = 48.dp)
                                .border(1.dp, EsquisseColors.StationeryBorder, RoundedCornerShape(20.dp))
                                .clip(RoundedCornerShape(20.dp))
                                .clickable(role = Role.Button) { showNewCarnetDialog = true },
                        ) {
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(6.dp),
                                modifier = Modifier.padding(horizontal = 14.dp),
                            ) {
                                Icon(
                                    imageVector = Icons.Default.Add,
                                    contentDescription = null,
                                    tint = EsquisseColors.StationeryInk,
                                    modifier = Modifier.size(18.dp),
                                )
                                Text(
                                    text = stringResource(R.string.carnet_new_button),
                                    color = EsquisseColors.StationeryInk,
                                    fontSize = 13.sp,
                                    fontWeight = FontWeight.Medium,
                                )
                            }
                        }
                    }
                }
            }

            // Étagère des carnets
            Row(
                horizontalArrangement = Arrangement.spacedBy(12.dp),
                modifier = Modifier
                    .fillMaxWidth()
                    .horizontalScroll(rememberScrollState())
                    .padding(horizontal = 20.dp, vertical = 4.dp),
            ) {
                carnets.forEach { carnet ->
                    val selected = carnet.meta.id == activeCarnetId
                    CarnetCoverCard(
                        carnet = carnet,
                        selected = selected,
                        shortWindow = shortWindow,
                        onSelect = {
                            if (selected && carnet.feuillets.isNotEmpty()) {
                                onResumeCarnet(carnet.meta.id)
                            } else {
                                onSelectCarnet(carnet.meta.id)
                            }
                        },
                        onRename = { carnetToRename = carnet },
                        onDuplicate = { onDuplicateCarnet(carnet.meta.id) },
                        onBackupPilmil = {
                            scope.launch {
                                val bytes = onMeasureCarnetBytes(carnet)
                                if (bytes > CarnetBackupVault.MAX_RAW_CARNET_BYTES) {
                                    val err = CarnetBackupException.TooLargeException(
                                        actualBytes = bytes,
                                        maxBytes = CarnetBackupVault.MAX_RAW_CARNET_BYTES,
                                    )
                                    vaultResultDialog = context.getString(R.string.backup_error_title) to
                                        mapBackupErrorMessage(context, err, isRestore = false)
                                } else {
                                    carnetToBackup = carnet
                                }
                            }
                        },
                        onDelete = { carnetToDelete = carnet },
                        onExportRecipes = { recipeCarnet = carnet },
                        onExportPdf = {
                            pdfCarnet = carnet
                            carnetPdfSaver.launch("${carnet.meta.title.ifBlank { "carnet" }}.pdf")
                        },
                    )
                }
            }

            Spacer(modifier = Modifier.height(if (shortWindow) 2.dp else 10.dp))

            // En-tête des feuillets du carnet actif
            if (tight) {
                Text(
                    text = activeCarnet?.meta?.title ?: "",
                    color = EsquisseColors.StationeryInk,
                    fontFamily = FontFamily.Serif,
                    fontSize = 18.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.padding(horizontal = 20.dp).semantics { heading() },
                )
            }
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 20.dp, vertical = if (shortWindow) 2.dp else 6.dp),
            ) {
                if (!tight) Text(
                    text = activeCarnet?.meta?.title ?: "",
                    color = EsquisseColors.StationeryInk,
                    fontFamily = FontFamily.Serif,
                    fontSize = 18.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f).semantics { heading() },
                )
                if (activeCarnet != null) {
                    Box {
                        val currentSortLabel = stringResource(sortLabel(activeCarnet.meta.sheetSort))
                        if (compact) {
                            IconButton(onClick = { sortMenuOpen = true }, modifier = Modifier.size(48.dp)) {
                                Icon(Icons.Default.Sort, currentSortLabel, tint = EsquisseColors.StationeryAccentInk)
                            }
                        } else {
                            TextButton(onClick = { sortMenuOpen = true }, modifier = Modifier.heightIn(min = 48.dp)) {
                                Icon(Icons.Default.Sort, null, tint = EsquisseColors.StationeryAccentInk, modifier = Modifier.size(18.dp))
                                Spacer(modifier = Modifier.width(4.dp))
                                Text(currentSortLabel, color = EsquisseColors.StationeryAccentInk, fontSize = 13.sp)
                            }
                        }
                        DropdownMenu(
                            expanded = sortMenuOpen,
                            onDismissRequest = { sortMenuOpen = false },
                            containerColor = EsquisseColors.StationeryCard,
                        ) {
                            SheetSort.entries.forEach { sort ->
                                DropdownMenuItem(
                                    text = {
                                        Text(
                                            stringResource(sortLabel(sort)),
                                            color = if (sort == activeCarnet.meta.sheetSort) EsquisseColors.StationeryAccentInk else EsquisseColors.StationeryInk,
                                        )
                                    },
                                    onClick = {
                                        sortMenuOpen = false
                                        onSetSheetSort(activeCarnet.meta.id, sort)
                                    },
                                )
                            }
                            DropdownMenuItem(
                                text = { Text(stringResource(R.string.sheet_reorder), color = EsquisseColors.StationeryInk) },
                                onClick = {
                                    sortMenuOpen = false
                                    reorderOpen = true
                                },
                            )
                        }
                    }
                }
                TextButton(
                    onClick = { showCustomFeuilletDialog = true },
                    modifier = Modifier.heightIn(min = 48.dp),
                ) {
                    Text(
                        text = stringResource(R.string.feuillet_custom_format_chip),
                        color = EsquisseColors.StationeryAccentInk,
                        fontSize = 13.sp,
                        fontWeight = FontWeight.Medium,
                    )
                }
                if (templates.isNotEmpty() && activeCarnetId.isNotEmpty()) {
                    TextButton(
                        onClick = { showTemplatesDialog = true },
                        modifier = Modifier.heightIn(min = 48.dp),
                    ) {
                        Text(
                            text = stringResource(R.string.ux_gabarits_title),
                            color = EsquisseColors.StationeryInk,
                            fontSize = 13.sp,
                            fontWeight = FontWeight.Medium,
                        )
                    }
                }
                if (activeCarnet != null && activeCarnet.feuillets.isNotEmpty()) {
                    TextButton(
                        onClick = { batchExportCarnet = activeCarnet },
                        modifier = Modifier.heightIn(min = 48.dp),
                    ) {
                        Text(
                            text = stringResource(R.string.ux_export_lot_title),
                            color = EsquisseColors.StationeryInk,
                            fontSize = 13.sp,
                            fontWeight = FontWeight.Medium,
                        )
                    }
                }
            }

            // Barre de recherche multi-carnets
            OutlinedTextField(
                value = searchQuery,
                onValueChange = { searchQuery = it },
                singleLine = true,
                placeholder = {
                    Text(
                        text = stringResource(R.string.gallery_search_hint),
                        color = EsquisseColors.StationeryMuted,
                        fontSize = 13.sp,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                },
                leadingIcon = {
                    Icon(
                        imageVector = Icons.Default.Search,
                        contentDescription = null,
                        tint = EsquisseColors.StationeryMuted,
                    )
                },
                trailingIcon = {
                    if (searchQuery.isNotEmpty()) {
                        IconButton(onClick = { searchQuery = "" }) {
                            Icon(
                                imageVector = Icons.Default.Close,
                                contentDescription = stringResource(R.string.gallery_search_clear),
                                tint = EsquisseColors.StationeryMuted,
                            )
                        }
                    }
                },
                shape = RoundedCornerShape(14.dp),
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 20.dp, vertical = if (shortWindow) 2.dp else 6.dp),
            )

            // Grille des feuillets (du carnet actif ou résultats de recherche multi-carnets)
            val isSearching = searchQuery.isNotBlank()
            val activePinnedIds = pinnedByCarnet[activeCarnetId].orEmpty()
            val pinnedMembersByCarnet = remember(carnets, pinnedByCarnet) {
                carnets.associate { c ->
                    c.meta.id to SheetOrganizer.pinnedMemberIds(c.feuillets, pinnedByCarnet[c.meta.id].orEmpty())
                }
            }
            val searchResults = remember(carnets, searchQuery) {
                if (isSearching) searchFeuillets(carnets, searchQuery) else emptyList()
            }
            val displayedResults: List<FeuilletSearchResult> = if (isSearching) {
                searchResults
            } else {
                activeCarnet?.let { c -> SheetOrganizer.order(c.feuillets, c.meta.sheetSort, c.meta.sheetOrder, activePinnedIds) }
                    .orEmpty().map { FeuilletSearchResult(it, "") }
            }
            if (displayedResults.isEmpty()) {
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .fillMaxWidth()
                        .weight(1f)
                        .padding(24.dp),
                ) {
                    Text(
                        text = if (isSearching) {
                            stringResource(R.string.gallery_search_empty_fmt, searchQuery.trim())
                        } else {
                            stringResource(R.string.gallery_empty_carnet)
                        },
                        color = EsquisseColors.StationeryMuted,
                        fontSize = 14.sp,
                    )
                }
            } else {
                LazyVerticalGrid(
                    columns = GridCells.Adaptive(minSize = if (compact) 136.dp else 196.dp),
                    contentPadding = PaddingValues(
                        start = if (compact) 16.dp else 20.dp,
                        end = if (compact) 16.dp else 20.dp,
                        top = 8.dp,
                        bottom = if (compact && !shortWindow) 156.dp else 100.dp,
                    ),
                    horizontalArrangement = Arrangement.spacedBy(if (compact) 12.dp else 16.dp),
                    verticalArrangement = Arrangement.spacedBy(if (compact) 12.dp else 16.dp),
                    modifier = Modifier
                        .fillMaxWidth()
                        .weight(1f),
                ) {
                    items(
                        items = displayedResults,
                        key = { "${it.feuillet.carnetId}/${it.feuillet.meta.id}" },
                    ) { item ->
                        val feuillet = item.feuillet
                        val carnetSheets = carnets.firstOrNull { it.meta.id == feuillet.carnetId }?.feuillets
                            ?: activeCarnet?.feuillets.orEmpty()
                        val isPinned = feuillet.meta.id in pinnedMembersByCarnet[feuillet.carnetId].orEmpty()
                        FeuilletCard(
                            feuillet = feuillet,
                            isPinned = isPinned,
                            branchLabel = when {
                                feuillet.meta.isVariant -> stringResource(
                                    R.string.gallery_variant_of_fmt,
                                    feuillet.meta.branchName ?: "",
                                    carnetSheets.firstOrNull { it.meta.id == feuillet.meta.parentId }?.meta?.title ?: "",
                                )
                                else -> SheetOrganizer.variantCount(carnetSheets, feuillet.meta.id).takeIf { it > 0 }?.let {
                                    pluralStringResource(R.plurals.gallery_variant_count, it, it)
                                }
                            },
                            carnetLabel = item.carnetTitle.takeIf { isSearching && it.isNotBlank() },
                            thumbVersion = thumbVersion,
                            onOpen = { onOpenFeuillet(feuillet) },
                            onTogglePin = { onSetSheetPinned(feuillet.carnetId, feuillet.meta.id, !isPinned) },
                            onRename = { feuilletToRename = feuillet },
                            onExportEditable = {
                                editableExport = feuillet
                                editableConfirm = true
                            },
                            onEditStyle = { feuilletToStyle = feuillet },
                            onDuplicate = {
                                onDuplicateFeuillet(feuillet.carnetId, feuillet.meta.id)
                            },
                            onDelete = { feuilletToDelete = feuillet },
                        )
                    }
                }
            }
        }

        // Deux entrées sans dialogue : le feuillet du Carnet (appui long = format personnalisé), et l'illustration ouverte
        // dans l'Atelier. On passe ensuite de l'un à l'autre sans rien perdre.
        val newSheet = {
            if (activeCarnetId.isNotEmpty()) {
                onCreateQuickFeuillet(activeCarnetId, defaultPortraitSize.first, defaultPortraitSize.second)
            }
        }
        val newIllustration = {
            if (activeCarnetId.isNotEmpty()) {
                onCreateIllustration(activeCarnetId, defaultPortraitSize.first, defaultPortraitSize.second)
            }
        }
        val buttonsModifier = Modifier.align(Alignment.BottomEnd).padding(if (shortWindow) 10.dp else 22.dp)
        if (compact && !shortWindow && !tight) {
            Column(horizontalAlignment = Alignment.End, verticalArrangement = Arrangement.spacedBy(8.dp), modifier = buttonsModifier) {
                IllustrationButton(newIllustration)
                NewSheetButton(newSheet) { showCustomFeuilletDialog = true }
            }
        } else {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(10.dp),
                modifier = buttonsModifier,
            ) {
                IllustrationButton(newIllustration, iconOnly = tight)
                NewSheetButton(newSheet) { showCustomFeuilletDialog = true }
            }
        }
    }

    // Dialogues & modales
    pdfImport?.let { state ->
        PdfImportDialog(
            state = state,
            onCancel = { pdfCancelled.set(true) },
            onContinue = { startPdfImport(it) },
            onClose = { pdfImport = null },
        )
    }
    if (reorderOpen && activeCarnet != null) {
        SheetReorderDialog(
            sheets = SheetOrganizer.order(activeCarnet.feuillets, activeCarnet.meta.sheetSort, activeCarnet.meta.sheetOrder)
                .filter { !it.meta.isVariant },
            onSave = { ids ->
                reorderOpen = false
                onSetSheetOrder(activeCarnet.meta.id, ids)
            },
            onDismiss = { reorderOpen = false },
        )
    }
    if (pdfBusy) {
        AlertDialog(
            onDismissRequest = {},
            containerColor = EsquisseColors.StationeryBg,
            confirmButton = {},
            text = { Text(stringResource(R.string.busy_pdf)) },
        )
    }
    activePrompt?.let { promptText ->
        AlertDialog(
            onDismissRequest = { activePrompt = null },
            containerColor = EsquisseColors.StationeryBg,
            title = {
                Text(
                    text = stringResource(R.string.prompt_dialog_title),
                    color = EsquisseColors.StationeryInk,
                    fontWeight = FontWeight.SemiBold,
                )
            },
            text = {
                Text(
                    text = promptText,
                    color = EsquisseColors.StationeryInk,
                    fontSize = 16.sp,
                )
            },
            confirmButton = {
                Button(
                    onClick = {
                        val chosen = promptText
                        activePrompt = null
                        if (activeCarnetId.isNotEmpty()) {
                            onOpenWithPrompt(
                                activeCarnetId,
                                chosen,
                                defaultPortraitSize.first,
                                defaultPortraitSize.second,
                            )
                        }
                    },
                    colors = ButtonDefaults.buttonColors(
                        containerColor = EsquisseColors.StationeryInk,
                        contentColor = EsquisseColors.StationeryBg,
                    ),
                ) {
                    Text(stringResource(R.string.prompt_draw_this))
                }
            },
            dismissButton = {
                Row {
                    TextButton(onClick = { activePrompt = promptRoller.next() }) {
                        Text(
                            text = stringResource(R.string.prompt_another),
                            color = EsquisseColors.StationeryAccentInk,
                        )
                    }
                    TextButton(onClick = { activePrompt = null }) {
                        Text(
                            text = stringResource(R.string.action_close),
                            color = EsquisseColors.StationeryMuted,
                        )
                    }
                }
            },
        )
    }

    if (showAboutDialog) {
        AboutDialog(onDismiss = { showAboutDialog = false })
    } else if (showGuideDialog) {
        UserGuideDialog(
            onDismiss = { showGuideDialog = false },
            onAbout = { showAboutDialog = true },
        )
    }

    if (showNewCarnetDialog) {
        CreateCarnetDialog(
            defaultTitle = stringResource(R.string.carnet_default_title, carnets.size + 1),
            onDismiss = { showNewCarnetDialog = false },
            onConfirm = { title, coverColor ->
                showNewCarnetDialog = false
                onCreateCarnet(title, coverColor)
            },
        )
    }

    carnetToRename?.let { carnet ->
        RenameDialog(
            title = stringResource(R.string.carnet_rename_title),
            initialName = carnet.meta.title,
            onDismiss = { carnetToRename = null },
            onConfirm = { newName ->
                onRenameCarnet(carnet.meta.id, newName)
                carnetToRename = null
            },
        )
    }

    carnetToDelete?.let { carnet ->
        ConfirmDeleteDialog(
            title = stringResource(R.string.carnet_delete_title),
            message = stringResource(R.string.ux_corbeille_carnet_message, carnet.meta.title),
            onDismiss = { carnetToDelete = null },
            onConfirm = {
                onDeleteCarnet(carnet.meta.id)
                carnetToDelete = null
            },
        )
    }

    feuilletToRename?.let { feuillet ->
        RenameDialog(
            title = stringResource(R.string.feuillet_rename_title),
            initialName = feuillet.meta.title,
            onDismiss = { feuilletToRename = null },
            onConfirm = { newName ->
                onRenameFeuillet(feuillet.carnetId, feuillet.meta.id, newName)
                feuilletToRename = null
            },
        )
    }

    feuilletToStyle?.let { feuillet ->
        PaperGridDialog(
            initialPaperArgb = feuillet.meta.paperColorArgb,
            initialGrid = feuillet.meta.gridType,
            onDismiss = { feuilletToStyle = null },
            onConfirm = { paperArgb, gridType ->
                onUpdateFeuilletStyle(feuillet.carnetId, feuillet.meta.id, paperArgb, gridType)
                feuilletToStyle = null
            },
        )
    }

    feuilletToDelete?.let { feuillet ->
        ConfirmDeleteDialog(
            title = stringResource(R.string.feuillet_delete_title),
            message = stringResource(R.string.ux_corbeille_sheet_message, feuillet.meta.title),
            onDismiss = { feuilletToDelete = null },
            onConfirm = {
                onDeleteFeuillet(feuillet.carnetId, feuillet.meta.id)
                feuilletToDelete = null
            },
        )
    }

    if (showCustomFeuilletDialog && activeCarnetId.isNotEmpty()) {
        CustomFeuilletDialog(
            defaultTitle = stringResource(
                R.string.feuillet_default_title,
                (activeCarnet?.feuillets?.size ?: 0) + 1,
            ),
            screenPortraitSize = defaultPortraitSize,
            budget = budget,
            capabilities = capabilities,
            onDismiss = { showCustomFeuilletDialog = false },
            onConfirm = { title, paperArgb, gridType, w, h, physicalPaper, isVector ->
                showCustomFeuilletDialog = false
                onCreateCustomFeuillet(activeCarnetId, title, paperArgb, gridType, w, h, physicalPaper, isVector)
            },
        )
    }

    batchExportCarnet?.let { carnet ->
        val ordered = remember(carnet) { SheetOrganizer.order(carnet.feuillets, carnet.meta.sheetSort) }
        fun launchBatchPicker(
            selectedOrdered: List<FeuilletEntry>,
            format: fr.pilmil.esquisse.export.BatchExportFormat,
        ) {
            pendingBatchSheets = selectedOrdered
            when (format) {
                fr.pilmil.esquisse.export.BatchExportFormat.PDF ->
                    batchPdfSaver.launch("${carnet.meta.title.ifBlank { "carnet" }}_lot.pdf")
                fr.pilmil.esquisse.export.BatchExportFormat.PNG ->
                    batchPngTreePicker.launch(null)
            }
        }
        BatchExportDialog(
            sheets = ordered,
            busy = batchBusy,
            progressText = batchProgressText,
            onExport = { selectedOrdered, format ->
                val maxW = selectedOrdered.maxOfOrNull { it.meta.widthPx } ?: 2048
                val maxH = selectedOrdered.maxOfOrNull { it.meta.heightPx } ?: 2048
                val required = fr.pilmil.esquisse.export.StoragePreflight.estimateExportBytes(
                    widthPx = maxW,
                    heightPx = maxH,
                    pageCount = selectedOrdered.size,
                )
                val check = fr.pilmil.esquisse.export.StoragePreflight.evaluate(
                    availableBytes = fr.pilmil.esquisse.export.StoragePreflight.availableBytesForDir(context.cacheDir),
                    requiredBytes = required,
                )
                if (check.status != fr.pilmil.esquisse.export.StorageCheckStatus.OK) {
                    pendingStorageWarning = Triple(check, selectedOrdered, format)
                } else {
                    launchBatchPicker(selectedOrdered, format)
                }
            },
            onCancelExport = {
                batchCancelled.set(true)
                fr.pilmil.esquisse.export.StoragePreflight.cleanTempFiles(context.cacheDir)
            },
            onDismiss = { batchExportCarnet = null },
        )
        pendingStorageWarning?.let { (check, selectedOrdered, format) ->
            StorageWarningDialog(
                check = check,
                onContinue = {
                    pendingStorageWarning = null
                    launchBatchPicker(selectedOrdered, format)
                },
                onChooseOtherLocation = {
                    pendingStorageWarning = null
                    launchBatchPicker(selectedOrdered, format)
                },
                onDismiss = { pendingStorageWarning = null },
            )
        }
    }

    if (showTemplatesDialog && activeCarnetId.isNotEmpty()) {
        AlertDialog(
            onDismissRequest = { showTemplatesDialog = false },
            shape = RoundedCornerShape(4.dp),
            tonalElevation = 0.dp,
            containerColor = EsquisseColors.StationeryBg,
            text = {
                Column(modifier = Modifier.verticalScroll(rememberScrollState())) {
                    SheetTemplatesPanel(
                        templates = templates,
                        onSave = {},
                        onApply = { template ->
                            showTemplatesDialog = false
                            onCreateFromTemplate(activeCarnetId, template)
                        },
                        onDelete = { template -> onDeleteTemplate(template.id) },
                        limitFor = { template ->
                            template.limitExceeded(
                                maxSide = budget.tier.maxCanvasSide,
                                maxArea = budget.tier.maxCanvasSide.toLong() * budget.tier.maxCanvasSide.toLong(),
                                maxLayers = budget.tier.maxLayers,
                            )
                        },
                    )
                }
            },
            confirmButton = {
                TextButton(onClick = { showTemplatesDialog = false }) {
                    Text(stringResource(R.string.action_close), color = EsquisseColors.StationeryInk)
                }
            },
        )
    }

    carnetToBackup?.let { carnet ->
        BackupPassphraseDialog(
            onDismiss = { carnetToBackup = null },
            onConfirm = { passphraseChars ->
                carnetToBackup = null
                pendingBackupCarnet = carnet
                pendingBackupPassphrase = passphraseChars
                createBackupLauncher.launch(sanitizePilmilFileName(carnet.meta.title))
            },
        )
    }

    pendingRestoreUri?.let { uri ->
        RestorePassphraseDialog(
            onDismiss = { pendingRestoreUri = null },
            onConfirm = { passphraseChars ->
                pendingRestoreUri = null
                scope.launch {
                    vaultProgressMessage = context.getString(R.string.restore_in_progress)
                    val result = onRestoreCarnet(uri, passphraseChars)
                    vaultProgressMessage = null
                    vaultResultDialog = result.fold(
                        onSuccess = { restored ->
                            context.getString(R.string.restore_success_title) to
                                context.getString(R.string.restore_success_message, restored.meta.title)
                        },
                        onFailure = { error ->
                            context.getString(R.string.restore_error_title) to
                                mapBackupErrorMessage(context, error, isRestore = true)
                        },
                    )
                }
            },
        )
    }

    vaultProgressMessage?.let { progressMsg ->
        BackupProgressDialog(message = progressMsg)
    }

    vaultResultDialog?.let { (title, message) ->
        BackupResultDialog(
            title = title,
            message = message,
            onDismiss = { vaultResultDialog = null },
        )
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun NewSheetButton(onClick: () -> Unit, onCustomFormat: () -> Unit) {
    val shape = RoundedCornerShape(26.dp)
    val customLabel = stringResource(R.string.feuillet_custom_format_chip)
    Surface(
        color = EsquisseColors.StationeryInk,
        shape = shape,
        shadowElevation = 4.dp,
        modifier = Modifier
            .clip(shape)
            .combinedClickable(
                role = Role.Button,
                onClick = onClick,
                onLongClickLabel = customLabel,
                onLongClick = onCustomFormat,
            ),
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            modifier = Modifier.heightIn(min = 54.dp).padding(horizontal = 20.dp, vertical = 6.dp),
        ) {
            Icon(Icons.Default.Add, contentDescription = null, tint = EsquisseColors.StationeryBg)
            Text(
                text = stringResource(R.string.feuillet_new_button),
                color = EsquisseColors.StationeryBg,
                fontSize = 15.sp,
                fontWeight = FontWeight.Medium,
            )
        }
    }
}

@Composable
private fun IllustrationButton(onClick: () -> Unit, iconOnly: Boolean = false) {
    val label = stringResource(R.string.gallery_new_illustration)
    val shape = RoundedCornerShape(24.dp)
    Surface(
        color = EsquisseColors.StationeryCard,
        shape = shape,
        shadowElevation = 3.dp,
        modifier = Modifier
            .border(1.dp, EsquisseColors.StationeryMuted, shape)
            .clip(shape)
            .clickable(role = Role.Button, onClick = onClick),
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            modifier = Modifier.heightIn(min = 48.dp).padding(horizontal = 16.dp, vertical = 6.dp),
        ) {
            Icon(
                Icons.Default.Layers,
                contentDescription = if (iconOnly) label else null,
                tint = EsquisseColors.StationeryInk,
                modifier = Modifier.size(20.dp),
            )
            if (!iconOnly) Text(
                text = label,
                color = EsquisseColors.StationeryInk,
                fontSize = 14.sp,
                fontWeight = FontWeight.Medium,
            )
        }
    }
}

@Composable
private fun CarnetCoverCard(
    carnet: CarnetEntry,
    selected: Boolean,
    shortWindow: Boolean,
    onSelect: () -> Unit,
    onRename: () -> Unit,
    onDuplicate: () -> Unit,
    onBackupPilmil: () -> Unit,
    onDelete: () -> Unit,
    onExportRecipes: () -> Unit,
    onExportPdf: () -> Unit = {},
) {
    var menuExpanded by remember { mutableStateOf(false) }
    val coverColor = Color(carnet.meta.coverColorArgb)
    val isDarkCover = coverColor.luminance() < 0.42f
    val titleColor = if (isDarkCover) Color(0xFFFAF7F2) else EsquisseColors.StationeryInk
    val subtitleColor = if (isDarkCover) Color(0xFFDED9CE) else EsquisseColors.StationeryMuted
    val borderColor = if (selected) EsquisseColors.StationeryAccentInk else EsquisseColors.StationeryBorder
    Surface(
        color = coverColor,
        shape = RoundedCornerShape(16.dp),
        shadowElevation = if (selected) 4.dp else 1.dp,
        modifier = Modifier
            .width(172.dp)
            .height(IntrinsicSize.Min)
            .heightIn(min = if (shortWindow) 56.dp else 84.dp)
            .border(if (selected) 2.5.dp else 1.dp, borderColor, RoundedCornerShape(16.dp))
            .clip(RoundedCornerShape(16.dp))
            .semantics { this.selected = selected }
            .clickable(role = Role.Button, onClick = onSelect),
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            modifier = Modifier.fillMaxSize(),
        ) {
            // Reliure verticale de carnet
            Box(
                modifier = Modifier
                    .width(10.dp)
                    .fillMaxHeight()
                    .background(Color.Black.copy(alpha = if (isDarkCover) 0.24f else 0.12f)),
            )
            Box(
                modifier = Modifier
                    .width(1.dp)
                    .fillMaxHeight()
                    .background(Color.Black.copy(alpha = 0.10f)),
            )
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier
                    .weight(1f)
                    .fillMaxHeight()
                    .padding(start = 10.dp, end = 4.dp),
            ) {
                Column(
                    verticalArrangement = Arrangement.Center,
                    modifier = Modifier.weight(1f),
                ) {
                    Text(
                        text = carnet.meta.title,
                        color = titleColor,
                        fontSize = 14.sp,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = if (largeText()) 2 else 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    Text(
                        text = pluralStringResource(R.plurals.carnet_sheet_count, carnet.feuillets.size, carnet.feuillets.size),
                        color = subtitleColor,
                        fontSize = 12.sp,
                    )
                }
                Box {
                    IconButton(
                        onClick = { menuExpanded = true },
                        modifier = Modifier.size(48.dp),
                    ) {
                        Icon(
                            imageVector = Icons.Default.MoreVert,
                            contentDescription = stringResource(R.string.menu_more_cd),
                            tint = titleColor,
                        )
                    }
                    DropdownMenu(
                        expanded = menuExpanded,
                        onDismissRequest = { menuExpanded = false },
                        containerColor = EsquisseColors.StationeryCard,
                    ) {
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.action_rename), color = EsquisseColors.StationeryInk) },
                            onClick = {
                                menuExpanded = false
                                onRename()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.action_duplicate), color = EsquisseColors.StationeryInk) },
                            onClick = {
                                menuExpanded = false
                                onDuplicate()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.export_pdf_carnet), color = EsquisseColors.StationeryInk) },
                            onClick = {
                                menuExpanded = false
                                onExportPdf()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.export_recipes)) },
                            onClick = {
                                menuExpanded = false
                                onExportRecipes()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.action_backup_pilmil), color = EsquisseColors.StationeryInk) },
                            onClick = {
                                menuExpanded = false
                                onBackupPilmil()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.action_delete), color = EsquisseColors.StationeryDanger) },
                            onClick = {
                                menuExpanded = false
                                onDelete()
                            },
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun FeuilletCard(
    feuillet: FeuilletEntry,
    isPinned: Boolean = false,
    branchLabel: String? = null,
    carnetLabel: String? = null,
    thumbVersion: Int,
    onOpen: () -> Unit,
    onExportEditable: () -> Unit,
    onTogglePin: () -> Unit = {},
    onRename: () -> Unit,
    onEditStyle: () -> Unit,
    onDuplicate: () -> Unit,
    onDelete: () -> Unit,
) {
    var menuExpanded by remember { mutableStateOf(false) }
    val thumbBitmap by produceState<ImageBitmap?>(
        initialValue = null,
        key1 = feuillet.thumbFile.absolutePath,
        key2 = feuillet.meta.updatedAtMs,
        key3 = thumbVersion,
    ) {
        value = loadThumbnailAsync(feuillet.thumbFile)
    }
    val pinActionCd = stringResource(
        if (isPinned) R.string.ux_epingles_unpin_cd else R.string.ux_epingles_pin_cd,
        feuillet.meta.title,
    )
    val borderColor = if (isPinned) EsquisseColors.StationeryAccentInk else EsquisseColors.StationeryBorder

    Surface(
        color = EsquisseColors.StationeryCard,
        shape = RoundedCornerShape(18.dp),
        shadowElevation = 2.dp,
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, borderColor, RoundedCornerShape(18.dp))
            .clip(RoundedCornerShape(18.dp))
            .semantics {
                customActions = listOf(
                    CustomAccessibilityAction(pinActionCd) {
                        onTogglePin()
                        true
                    },
                )
            }
            .clickable(role = Role.Button, onClick = onOpen),
    ) {
        Column {
            Box(
                modifier = Modifier
                    .fillMaxWidth()
                    .aspectRatio(4f / 3f)
                    .background(Color(feuillet.meta.paperColorArgb)),
            ) {
                val bmp = thumbBitmap
                if (bmp != null) {
                    Image(
                        bitmap = bmp,
                        contentDescription = feuillet.meta.title,
                        contentScale = ContentScale.Fit,
                        modifier = Modifier.fillMaxSize(),
                    )
                } else {
                    GridPreviewCanvas(
                        gridType = feuillet.meta.gridType,
                        modifier = Modifier.fillMaxSize(),
                    )
                }
            }
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(start = 12.dp, end = 4.dp, top = 6.dp, bottom = 6.dp),
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = feuillet.meta.title,
                        color = EsquisseColors.StationeryInk,
                        fontSize = 14.sp,
                        fontWeight = FontWeight.Medium,
                        maxLines = if (largeText()) 2 else 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    if (isPinned) {
                        val pinBadgeLabel = stringResource(R.string.ux_epingles_badge)
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(4.dp),
                            modifier = Modifier.clearAndSetSemantics {
                                contentDescription = pinBadgeLabel
                            },
                        ) {
                            Icon(
                                imageVector = PushPinIcon,
                                contentDescription = null,
                                tint = EsquisseColors.StationeryAccentInk,
                                modifier = Modifier.size(12.dp),
                            )
                            Text(
                                text = pinBadgeLabel.uppercase(),
                                color = EsquisseColors.StationeryAccentInk,
                                fontFamily = FontFamily.Monospace,
                                fontSize = 11.sp,
                                fontWeight = FontWeight.Medium,
                                letterSpacing = 0.08.em,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }
                    if (branchLabel != null) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Icon(
                                Icons.Default.CallSplit,
                                null,
                                tint = EsquisseColors.StationeryAccentInk,
                                modifier = Modifier.size(12.dp),
                            )
                            Spacer(modifier = Modifier.width(4.dp))
                            Text(
                                text = branchLabel,
                                color = EsquisseColors.StationeryAccentInk,
                                fontSize = 12.sp,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }
                    if (carnetLabel != null) {
                        Text(
                            text = carnetLabel,
                            color = EsquisseColors.StationeryMuted,
                            fontSize = 12.sp,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    } else if (feuillet.meta.gridType != GridType.NONE) {
                        Text(
                            text = gridLabel(feuillet.meta.gridType),
                            color = EsquisseColors.StationeryMuted,
                            fontSize = 12.sp,
                        )
                    }
                }
                Box {
                    IconButton(
                        onClick = { menuExpanded = true },
                        modifier = Modifier.size(48.dp),
                    ) {
                        Icon(
                            imageVector = Icons.Default.MoreVert,
                            contentDescription = stringResource(R.string.menu_more_cd),
                            tint = EsquisseColors.StationeryMuted,
                        )
                    }
                    DropdownMenu(
                        expanded = menuExpanded,
                        onDismissRequest = { menuExpanded = false },
                        containerColor = EsquisseColors.StationeryCard,
                    ) {
                        DropdownMenuItem(
                            text = {
                                Text(
                                    text = stringResource(if (isPinned) R.string.ux_epingles_unpin else R.string.ux_epingles_pin),
                                    color = EsquisseColors.StationeryInk,
                                )
                            },
                            onClick = {
                                menuExpanded = false
                                onTogglePin()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.action_rename)) },
                            onClick = {
                                menuExpanded = false
                                onRename()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.action_paper_grid)) },
                            onClick = {
                                menuExpanded = false
                                onEditStyle()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.editable_png)) },
                            onClick = {
                                menuExpanded = false
                                onExportEditable()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.action_duplicate)) },
                            onClick = {
                                menuExpanded = false
                                onDuplicate()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.action_delete), color = EsquisseColors.StationeryDanger) },
                            onClick = {
                                menuExpanded = false
                                onDelete()
                            },
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun GridPreviewCanvas(
    gridType: GridType,
    modifier: Modifier = Modifier,
) {
    if (gridType == GridType.NONE) return
    Canvas(modifier = modifier) {
        val lineColor = Color(0x285C5A55)
        val step = 22.dp.toPx()
        when (gridType) {
            GridType.DOTS -> {
                var x = step
                while (x < size.width) {
                    var y = step
                    while (y < size.height) {
                        drawCircle(color = lineColor, radius = 1.4.dp.toPx(), center = Offset(x, y))
                        y += step
                    }
                    x += step
                }
            }
            GridType.SQUARES -> {
                var x = step
                while (x < size.width) {
                    drawLine(lineColor, Offset(x, 0f), Offset(x, size.height), strokeWidth = 1f)
                    x += step
                }
                var y = step
                while (y < size.height) {
                    drawLine(lineColor, Offset(0f, y), Offset(size.width, y), strokeWidth = 1f)
                    y += step
                }
            }
            GridType.ISO -> {
                val diagStep = step * 1.4f
                var x = -size.height
                while (x < size.width + size.height) {
                    drawLine(lineColor, Offset(x, 0f), Offset(x + size.height * 0.6f, size.height), strokeWidth = 1f)
                    drawLine(lineColor, Offset(x, size.height), Offset(x + size.height * 0.6f, 0f), strokeWidth = 1f)
                    x += diagStep
                }
            }
            GridType.THIRDS -> {
                val x1 = size.width / 3f
                val x2 = size.width * 2f / 3f
                val y1 = size.height / 3f
                val y2 = size.height * 2f / 3f
                drawLine(lineColor, Offset(x1, 0f), Offset(x1, size.height), strokeWidth = 1.5f)
                drawLine(lineColor, Offset(x2, 0f), Offset(x2, size.height), strokeWidth = 1.5f)
                drawLine(lineColor, Offset(0f, y1), Offset(size.width, y1), strokeWidth = 1.5f)
                drawLine(lineColor, Offset(0f, y2), Offset(size.width, y2), strokeWidth = 1.5f)
            }
            GridType.NONE -> Unit
        }
    }
}

private suspend fun loadThumbnailAsync(file: File): ImageBitmap? = withContext(Dispatchers.IO) {
    if (!file.isFile || file.length() <= 0L) return@withContext null
    val opts = BitmapFactory.Options().apply {
        inPreferredConfig = Bitmap.Config.ARGB_8888
    }
    BitmapFactory.decodeFile(file.absolutePath, opts)?.asImageBitmap()
}

@Composable
private fun gridLabel(gridType: GridType): String = when (gridType) {
    GridType.NONE -> stringResource(R.string.grid_none)
    GridType.DOTS -> stringResource(R.string.grid_dots)
    GridType.SQUARES -> stringResource(R.string.grid_squares)
    GridType.ISO -> stringResource(R.string.grid_iso)
    GridType.THIRDS -> stringResource(R.string.grid_thirds)
}

/** Pastille de teinte : 48 dp au toucher, 34 dp à l'œil. */
@Composable
private fun PaperSwatch(argb: Int, selected: Boolean, description: String, onClick: () -> Unit) {
    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .size(48.dp)
            .clip(CircleShape)
            .selectable(selected, role = Role.RadioButton, onClick = onClick)
            .semantics { contentDescription = description },
    ) {
        Box(
            modifier = Modifier
                .size(34.dp)
                .clip(CircleShape)
                .background(Color(argb))
                .border(
                    width = if (selected) 3.dp else 1.dp,
                    color = if (selected) EsquisseColors.StationeryAccentInk else EsquisseColors.StationeryMuted,
                    shape = CircleShape,
                ),
        )
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun CreateCarnetDialog(
    defaultTitle: String,
    onDismiss: () -> Unit,
    onConfirm: (title: String, coverColorArgb: Int) -> Unit,
) {
    var title by remember { mutableStateOf(defaultTitle) }
    var coverColor by remember { mutableIntStateOf(CarnetMeta.DEFAULT_COVER_COLOR) }

    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = EsquisseColors.StationeryBg,
        title = { Text(stringResource(R.string.carnet_new_title), color = EsquisseColors.StationeryInk) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                OutlinedTextField(
                    value = title,
                    onValueChange = { title = it },
                    singleLine = true,
                    label = { Text(stringResource(R.string.field_title)) },
                )
                FlowRow {
                    CarnetMeta.COVER_PALETTE.forEachIndexed { i, argb ->
                        PaperSwatch(argb, argb == coverColor, stringResource(R.string.cover_color_named, i + 1, colorHex(argb))) {
                            coverColor = argb
                        }
                    }
                }
            }
        },
        confirmButton = {
            Button(
                onClick = { onConfirm(title, coverColor) },
                colors = ButtonDefaults.buttonColors(
                    containerColor = EsquisseColors.StationeryInk,
                    contentColor = EsquisseColors.StationeryBg,
                ),
            ) {
                Text(stringResource(R.string.action_create))
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text(stringResource(R.string.action_cancel), color = EsquisseColors.StationeryMuted)
            }
        },
    )
}

@Composable
private fun RenameDialog(
    title: String,
    initialName: String,
    onDismiss: () -> Unit,
    onConfirm: (String) -> Unit,
) {
    var name by remember { mutableStateOf(initialName) }
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = EsquisseColors.StationeryBg,
        title = { Text(title, color = EsquisseColors.StationeryInk) },
        text = {
            OutlinedTextField(
                value = name,
                onValueChange = { name = it },
                singleLine = true,
                label = { Text(stringResource(R.string.field_title)) },
            )
        },
        confirmButton = {
            Button(
                onClick = { onConfirm(name) },
                colors = ButtonDefaults.buttonColors(
                    containerColor = EsquisseColors.StationeryInk,
                    contentColor = EsquisseColors.StationeryBg,
                ),
            ) {
                Text(stringResource(R.string.action_save))
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text(stringResource(R.string.action_cancel), color = EsquisseColors.StationeryMuted)
            }
        },
    )
}

@Composable
private fun TrashDialog(
    entries: List<TrashEntry>,
    onRestore: (String) -> Unit,
    onDelete: (String) -> Unit,
    onEmpty: () -> Unit,
    onDismiss: () -> Unit,
) {
    var toDelete by remember { mutableStateOf<TrashEntry?>(null) }
    var confirmEmpty by remember { mutableStateOf(false) }
    val dates = remember { DateFormat.getDateInstance(DateFormat.MEDIUM) }
    val shape = RoundedCornerShape(4.dp)
    Dialog(onDismissRequest = onDismiss, properties = DialogProperties(usePlatformDefaultWidth = false)) {
        Column(
            Modifier
                .fillMaxSize()
                .background(EsquisseColors.StationeryBg)
                .safeDrawingPadding(),
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp),
            ) {
                Text(
                    text = stringResource(R.string.ux_corbeille_title),
                    color = EsquisseColors.StationeryInk,
                    fontFamily = FontFamily.Serif,
                    fontSize = 22.sp,
                    modifier = Modifier.weight(1f).semantics { heading() },
                )
                if (entries.isNotEmpty()) {
                    TextButton(onClick = { confirmEmpty = true }, shape = shape) {
                        Text(stringResource(R.string.ux_corbeille_empty_action), color = EsquisseColors.StationeryDanger)
                    }
                    TextButton(onClick = onDismiss, shape = shape) {
                        Text(stringResource(R.string.action_close), color = EsquisseColors.StationeryInk)
                    }
                }
            }
            HorizontalDivider(thickness = 1.dp, color = EsquisseColors.StationeryBorder)
            if (entries.isEmpty()) {
                Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text(stringResource(R.string.ux_corbeille_empty_state), color = EsquisseColors.StationeryInk)
                    TextButton(onClick = onDismiss, shape = shape) {
                        Text(stringResource(R.string.action_close), color = EsquisseColors.StationeryInk)
                    }
                }
            }
            LazyColumn(Modifier.weight(1f)) {
                items(entries, key = { it.id }) { entry ->
                    Column(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp)) {
                        Text(entry.title, color = EsquisseColors.StationeryInk, fontSize = 16.sp)
                        val origin = if (entry.kind == TrashKind.CARNET) {
                            stringResource(R.string.ux_corbeille_kind_carnet)
                        } else {
                            entry.carnetTitle
                        }
                        Text(
                            text = "$origin · ${dates.format(Date(entry.deletedAtMs))}",
                            color = EsquisseColors.StationeryMuted,
                            fontFamily = FontFamily.Monospace,
                            fontSize = 12.sp,
                        )
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            val restoreLabel = stringResource(R.string.ux_corbeille_restore_cd, entry.title)
                            TextButton(
                                onClick = { onRestore(entry.id) },
                                shape = shape,
                                modifier = Modifier.semantics { contentDescription = restoreLabel },
                            ) {
                                Text(stringResource(R.string.ux_corbeille_restore), color = EsquisseColors.StationeryAccentInk)
                            }
                            val deleteLabel = stringResource(R.string.ux_corbeille_delete_cd, entry.title)
                            TextButton(
                                onClick = { toDelete = entry },
                                shape = shape,
                                modifier = Modifier.semantics { contentDescription = deleteLabel },
                            ) {
                                Text(stringResource(R.string.action_delete), color = EsquisseColors.StationeryDanger)
                            }
                        }
                    }
                    HorizontalDivider(thickness = 1.dp, color = EsquisseColors.StationeryBorder)
                }
            }
        }
    }
    toDelete?.let { entry ->
        ConfirmDeleteDialog(
            title = stringResource(R.string.ux_corbeille_delete_title),
            message = stringResource(R.string.ux_corbeille_delete_message, entry.title),
            onDismiss = { toDelete = null },
            onConfirm = {
                onDelete(entry.id)
                toDelete = null
            },
        )
    }
    if (confirmEmpty) {
        ConfirmDeleteDialog(
            title = stringResource(R.string.ux_corbeille_empty_title),
            message = stringResource(R.string.ux_corbeille_empty_message),
            onDismiss = { confirmEmpty = false },
            onConfirm = {
                onEmpty()
                confirmEmpty = false
            },
        )
    }
}

@Composable
private fun ConfirmDeleteDialog(
    title: String,
    message: String,
    onDismiss: () -> Unit,
    onConfirm: () -> Unit,
) {
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = EsquisseColors.StationeryBg,
        title = { Text(title, color = EsquisseColors.StationeryInk) },
        text = { Text(message, color = EsquisseColors.StationeryMuted) },
        confirmButton = {
            Button(
                onClick = onConfirm,
                colors = ButtonDefaults.buttonColors(
                    containerColor = EsquisseColors.StationeryDanger,
                    contentColor = Color.White,
                ),
            ) {
                Text(stringResource(R.string.action_delete))
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text(stringResource(R.string.action_cancel), color = EsquisseColors.StationeryMuted)
            }
        },
    )
}

@Composable
private fun PaperGridDialog(
    initialPaperArgb: Int,
    initialGrid: GridType,
    onDismiss: () -> Unit,
    onConfirm: (paperArgb: Int, gridType: GridType) -> Unit,
) {
    var paperArgb by remember { mutableIntStateOf(initialPaperArgb) }
    var gridType by remember { mutableStateOf(initialGrid) }

    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = EsquisseColors.StationeryBg,
        title = { Text(stringResource(R.string.action_paper_grid), color = EsquisseColors.StationeryInk) },
        text = {
            PaperAndGridSelector(
                selectedPaperArgb = paperArgb,
                selectedGrid = gridType,
                onSelectPaper = { paperArgb = it },
                onSelectGrid = { gridType = it },
            )
        },
        confirmButton = {
            Button(
                onClick = { onConfirm(paperArgb, gridType) },
                colors = ButtonDefaults.buttonColors(
                    containerColor = EsquisseColors.StationeryInk,
                    contentColor = EsquisseColors.StationeryBg,
                ),
            ) {
                Text(stringResource(R.string.action_save))
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text(stringResource(R.string.action_cancel), color = EsquisseColors.StationeryMuted)
            }
        },
    )
}

@Composable
private fun CustomFeuilletDialog(
    defaultTitle: String,
    screenPortraitSize: Pair<Int, Int>,
    budget: fr.pilmil.esquisse.engine.MemoryBudgetResult,
    capabilities: AtelierCapabilities?,
    onDismiss: () -> Unit,
    onConfirm: (
        title: String,
        paperArgb: Int,
        gridType: GridType,
        widthPx: Int,
        heightPx: Int,
        physicalPaper: PaperFormat?,
        isVector: Boolean,
    ) -> Unit,
) {
    var title by remember { mutableStateOf(defaultTitle) }
    var paperArgb by remember { mutableIntStateOf(PaperTint.DEFAULT.argb) }
    var gridType by remember { mutableStateOf(GridType.NONE) }
    var widthText by remember { mutableStateOf(screenPortraitSize.first.toString()) }
    var heightText by remember { mutableStateOf(screenPortraitSize.second.toString()) }
    var isVector by remember { mutableStateOf(false) }

    var printMode by remember { mutableStateOf(false) }
    var widthMm by remember { mutableStateOf("210") }
    var heightMm by remember { mutableStateOf("297") }
    var dpi by remember { mutableStateOf("150") }
    val paper = PaperFormat(widthMm.toDoubleOrNull() ?: 0.0, heightMm.toDoubleOrNull() ?: 0.0, dpi.toIntOrNull() ?: 0)
    val dimensions = if (printMode) paper.pixels() else {
        val w = widthText.toIntOrNull()
        val h = heightText.toIntOrNull()
        if (w != null && h != null) w to h else null
    }
    val fits = dimensions?.let { CanvasFormats.fits(it.first, it.second, budget) } == true
    val adaptedDpi = remember(printMode, fits, paper, budget) {
        if (printMode && !fits && dimensions != null) CanvasFormats.lowerCompatibleDpi(paper, budget) else null
    }
    val advisedLayers = capabilities?.advisedLayerCount
        ?: AtelierCapabilities.of(DeviceProfile.sessionClass(), budget).advisedLayerCount
    val highDefPresets = capabilities?.highDefPresets.orEmpty()

    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = EsquisseColors.StationeryBg,
        title = { Text(stringResource(R.string.feuillet_custom_title), color = EsquisseColors.StationeryInk) },
        text = {
            Column(
                verticalArrangement = Arrangement.spacedBy(12.dp),
                modifier = Modifier.widthIn(max = 420.dp).heightIn(max = 560.dp).verticalScroll(rememberScrollState()),
            ) {
                OutlinedTextField(
                    value = title,
                    onValueChange = { title = it },
                    singleLine = true,
                    label = { Text(stringResource(R.string.field_title)) },
                )

                Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    FormatPresetChip(stringResource(R.string.canvas_screen)) { printMode = false }
                    FormatPresetChip(stringResource(R.string.canvas_print)) { printMode = true }
                    FormatPresetChip(stringResource(R.string.canvas_rotate)) {
                        if (printMode) {
                            val old = widthMm
                            widthMm = heightMm
                            heightMm = old
                        } else {
                            val old = widthText
                            widthText = heightText
                            heightText = old
                        }
                    }
                }
                Row(
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    modifier = Modifier.horizontalScroll(rememberScrollState()),
                ) {
                    if (printMode) {
                        CanvasFormats.paperSizes.forEachIndexed { index, size ->
                            FormatPresetChip("A${5 - index}") {
                                val landscape = paper.widthMm > paper.heightMm
                                widthMm = (if (landscape) size.second else size.first).toString()
                                heightMm = (if (landscape) size.first else size.second).toString()
                                val compatible = (listOfNotNull(dpi.toIntOrNull()) + listOf(300, 200, 150, 100, 72)).firstOrNull { candidate ->
                                    PaperFormat(widthMm.toDouble(), heightMm.toDouble(), candidate).pixels()?.let {
                                        CanvasFormats.fits(it.first, it.second, budget)
                                    } == true
                                }
                                if (compatible != null) dpi = compatible.toString()
                            }
                        }
                    } else {
                        listOf(false, true).forEach { tablet ->
                            FormatPresetChip(stringResource(if (tablet) R.string.canvas_tablet else R.string.canvas_phone)) {
                                val size = CanvasFormats.screenRatio(
                                    minOf(screenPortraitSize.first, screenPortraitSize.second), tablet,
                                    (widthText.toIntOrNull() ?: 0) > (heightText.toIntOrNull() ?: 0), budget,
                                )
                                widthText = size.first.toString()
                                heightText = size.second.toString()
                            }
                        }
                    }
                }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedTextField(
                        value = if (printMode) widthMm else widthText,
                        onValueChange = { if (printMode) widthMm = it.filter(Char::isDigit).take(4) else widthText = it.filter(Char::isDigit).take(4) },
                        singleLine = true,
                        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                        label = { Text(stringResource(if (printMode) R.string.canvas_width_mm else R.string.format_width_px)) },
                        modifier = Modifier.weight(1f),
                    )
                    OutlinedTextField(
                        value = if (printMode) heightMm else heightText,
                        onValueChange = { if (printMode) heightMm = it.filter(Char::isDigit).take(4) else heightText = it.filter(Char::isDigit).take(4) },
                        singleLine = true,
                        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                        label = { Text(stringResource(if (printMode) R.string.canvas_height_mm else R.string.format_height_px)) },
                        modifier = Modifier.weight(1f),
                    )
                    if (printMode) {
                        OutlinedTextField(
                            value = dpi,
                            onValueChange = { dpi = it.filter(Char::isDigit).take(4) },
                            singleLine = true,
                            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                            label = { Text(stringResource(R.string.canvas_dpi)) },
                            modifier = Modifier.weight(1f),
                        )
                    }
                }
                Text(
                    text = dimensions?.let { "${it.first} × ${it.second} px" } ?: stringResource(R.string.canvas_invalid),
                    color = EsquisseColors.StationeryInk,
                )
                Text(
                    text = if (fits) stringResource(R.string.canvas_capacity, advisedLayers) else stringResource(R.string.canvas_over_budget),
                    color = EsquisseColors.StationeryMuted,
                )

                if (adaptedDpi != null) {
                    TextButton(onClick = { dpi = adaptedDpi.toString() }) {
                        Text(stringResource(R.string.canvas_adapt_dpi))
                    }
                }

                PaperAndGridSelector(
                    selectedPaperArgb = paperArgb,
                    selectedGrid = gridType,
                    onSelectPaper = { paperArgb = it },
                    onSelectGrid = { gridType = it },
                )

                Text(
                    text = stringResource(R.string.ux_vector_mode_label),
                    color = EsquisseColors.StationeryInk,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.Medium,
                )
                Row(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier.horizontalScroll(rememberScrollState()),
                ) {
                    FormatChoiceChip(
                        label = stringResource(R.string.ux_vector_mode_pixels),
                        selected = !isVector,
                        onClick = { isVector = false },
                    )
                    FormatChoiceChip(
                        label = stringResource(R.string.ux_vector_mode_svg),
                        selected = isVector,
                        onClick = { isVector = true },
                    )
                }
            }
        },
        confirmButton = {
            Button(
                enabled = fits,
                onClick = {
                    dimensions?.let { onConfirm(title, paperArgb, gridType, it.first, it.second, if (printMode) paper else null, isVector) }
                },
                colors = ButtonDefaults.buttonColors(
                    containerColor = EsquisseColors.StationeryInk,
                    contentColor = EsquisseColors.StationeryBg,
                ),
            ) {
                Text(stringResource(R.string.action_create))
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text(stringResource(R.string.action_cancel), color = EsquisseColors.StationeryMuted)
            }
        },
    )
}

@Composable
private fun FormatChoiceChip(
    label: String,
    selected: Boolean,
    onClick: () -> Unit,
) {
    Surface(
        color = if (selected) EsquisseColors.StationeryInk else EsquisseColors.StationerySurface,
        shape = RoundedCornerShape(10.dp),
        modifier = Modifier
            .heightIn(min = 48.dp)
            .border(
                if (selected) 2.dp else 1.dp,
                if (selected) EsquisseColors.StationeryInk else EsquisseColors.StationeryBorder,
                RoundedCornerShape(10.dp),
            )
            .clip(RoundedCornerShape(10.dp))
            .selectable(selected = selected, role = Role.RadioButton, onClick = onClick),
    ) {
        Box(
            contentAlignment = Alignment.Center,
            modifier = Modifier.heightIn(min = 48.dp).padding(horizontal = 14.dp),
        ) {
            Text(
                text = label,
                color = if (selected) EsquisseColors.StationeryBg else EsquisseColors.StationeryInk,
                fontSize = 13.sp,
                fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
            )
        }
    }
}

@Composable
private fun FormatPresetChip(
    label: String,
    onClick: () -> Unit,
) {
    Surface(
        color = EsquisseColors.StationerySurface,
        shape = RoundedCornerShape(4.dp),
        modifier = Modifier
            .heightIn(min = 48.dp)
            .border(1.dp, EsquisseColors.StationeryBorder, RoundedCornerShape(4.dp))
            .clip(RoundedCornerShape(4.dp))
            .clickable(role = Role.Button, onClick = onClick),
    ) {
        Box(
            contentAlignment = Alignment.Center,
            modifier = Modifier.heightIn(min = 48.dp).padding(horizontal = 12.dp),
        ) {
            Text(text = label, color = EsquisseColors.StationeryInk, fontSize = 12.sp)
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun PaperAndGridSelector(
    selectedPaperArgb: Int,
    selectedGrid: GridType,
    onSelectPaper: (Int) -> Unit,
    onSelectGrid: (GridType) -> Unit,
) {
    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Text(
            text = stringResource(R.string.paper_tint_label),
            color = EsquisseColors.StationeryInk,
            fontSize = 13.sp,
            fontWeight = FontWeight.Medium,
        )
        FlowRow {
            PaperTint.entries.forEachIndexed { i, tint ->
                PaperSwatch(
                    tint.argb,
                    tint.argb == selectedPaperArgb,
                    stringResource(R.string.paper_tint_named, i + 1, colorHex(tint.argb)),
                ) { onSelectPaper(tint.argb) }
            }
        }
        Text(
            text = stringResource(R.string.grid_label),
            color = EsquisseColors.StationeryInk,
            fontSize = 13.sp,
            fontWeight = FontWeight.Medium,
        )
        Row(
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier.horizontalScroll(rememberScrollState()),
        ) {
            GridType.entries.forEach { grid ->
                val selected = grid == selectedGrid
                Surface(
                    color = if (selected) EsquisseColors.StationeryInk else EsquisseColors.StationerySurface,
                    shape = RoundedCornerShape(12.dp),
                    modifier = Modifier
                        .heightIn(min = 48.dp)
                        .border(1.dp, EsquisseColors.StationeryBorder, RoundedCornerShape(12.dp))
                        .clip(RoundedCornerShape(12.dp))
                        .selectable(selected, role = Role.RadioButton) { onSelectGrid(grid) },
                ) {
                    Box(
                        contentAlignment = Alignment.Center,
                        modifier = Modifier.heightIn(min = 48.dp).padding(horizontal = 12.dp),
                    ) {
                        Text(
                            text = gridLabel(grid),
                            color = if (selected) EsquisseColors.StationeryBg else EsquisseColors.StationeryInk,
                            fontSize = 12.sp,
                        )
                    }
                }
            }
        }
    }
}

private val PushPinIcon: ImageVector by lazy {
    ImageVector.Builder(
        name = "PushPin",
        defaultWidth = 24.dp,
        defaultHeight = 24.dp,
        viewportWidth = 24f,
        viewportHeight = 24f,
    ).addPath(
        pathData = PathBuilder().apply {
            moveTo(16f, 9f)
            verticalLineTo(4f)
            horizontalLineToRelative(1f)
            verticalLineTo(2f)
            horizontalLineTo(7f)
            verticalLineToRelative(2f)
            horizontalLineToRelative(1f)
            verticalLineToRelative(5f)
            lineTo(5f, 12f)
            verticalLineToRelative(2f)
            horizontalLineToRelative(6f)
            verticalLineToRelative(7f)
            lineToRelative(1f, 1f)
            lineToRelative(1f, -1f)
            verticalLineToRelative(-7f)
            horizontalLineToRelative(6f)
            verticalLineToRelative(-2f)
            lineToRelative(-3f, -3f)
            close()
        }.nodes,
        fill = SolidColor(Color.Black),
    ).build()
}

private fun sortLabel(sort: SheetSort): Int = when (sort) {
    SheetSort.RECENT -> R.string.sheet_sort_recent
    SheetSort.CREATED -> R.string.sheet_sort_created
    SheetSort.NAME -> R.string.sheet_sort_name
    SheetSort.MANUAL -> R.string.sheet_sort_manual
}

/**
 * Réorganisation manuelle des feuillets (retour d'essai : « réorganisation manuelle ») : appui long sur une ligne puis
 * glisser, ou la poignée. Les variantes suivent leur original.
 */
@Composable
private fun SheetReorderDialog(
    sheets: List<FeuilletEntry>,
    onSave: (List<String>) -> Unit,
    onDismiss: () -> Unit,
) {
    var order by remember(sheets) { mutableStateOf(sheets) }
    var dragId by remember { mutableStateOf<String?>(null) }
    var dragDy by remember { mutableFloatStateOf(0f) }
    var rowPx by remember { mutableIntStateOf(1) }
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = EsquisseColors.StationeryBg,
        title = { Text(stringResource(R.string.sheet_reorder)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Text(stringResource(R.string.sheet_reorder_hint_buttons), fontSize = 12.sp, color = EsquisseColors.StationeryMuted)
                Column(modifier = Modifier.heightIn(max = 420.dp).verticalScroll(rememberScrollState())) {
                    order.forEachIndexed { index, sheet ->
                        androidx.compose.runtime.key(sheet.meta.id) {
                            val dragging = dragId == sheet.meta.id
                            fun moveBy(delta: Int) {
                                val from = order.indexOfFirst { it.meta.id == sheet.meta.id }
                                val to = (from + delta).coerceIn(0, order.lastIndex)
                                if (from >= 0 && to != from) order = order.toMutableList().also { l -> l.add(to, l.removeAt(from)) }
                            }
                            fun endDrag() {
                                moveBy((dragDy / rowPx.coerceAtLeast(1)).roundToInt())
                                dragId = null
                                dragDy = 0f
                            }
                            val upLabel = stringResource(R.string.sheet_move_up, sheet.meta.title)
                            val downLabel = stringResource(R.string.sheet_move_down, sheet.meta.title)
                            val handleLabel = stringResource(R.string.layer_drag_named, sheet.meta.title)
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                modifier = Modifier
                                    .zIndex(if (dragging) 1f else 0f)
                                    .offset { IntOffset(0, if (dragging) dragDy.roundToInt() else 0) }
                                    .fillMaxWidth()
                                    .heightIn(min = 52.dp)
                                    .onSizeChanged { rowPx = it.height }
                                    .clip(RoundedCornerShape(10.dp))
                                    .background(if (dragging) EsquisseColors.StationeryBorder else Color.Transparent)
                                    .semantics {
                                        customActions = buildList {
                                            if (index > 0) add(CustomAccessibilityAction(upLabel) { moveBy(-1); true })
                                            if (index < order.lastIndex) add(CustomAccessibilityAction(downLabel) { moveBy(1); true })
                                        }
                                    }
                                    .pointerInput(sheet.meta.id) {
                                        detectDragGesturesAfterLongPress(
                                            onDragStart = { dragId = sheet.meta.id; dragDy = 0f },
                                            onDrag = { ch, amount -> ch.consume(); dragDy += amount.y },
                                            onDragEnd = { endDrag() },
                                            onDragCancel = { endDrag() },
                                        )
                                    },
                            ) {
                                Box(
                                    contentAlignment = Alignment.Center,
                                    modifier = Modifier
                                        .size(48.dp)
                                        .semantics { contentDescription = handleLabel }
                                        .pointerInput(sheet.meta.id) {
                                            detectVerticalDragGestures(
                                                onDragStart = { dragId = sheet.meta.id; dragDy = 0f },
                                                onVerticalDrag = { ch, dy -> ch.consume(); dragDy += dy },
                                                onDragEnd = { endDrag() },
                                                onDragCancel = { endDrag() },
                                            )
                                        },
                                ) { Icon(Icons.Default.DragHandle, null, tint = EsquisseColors.StationeryMuted) }
                                Text(
                                    "${index + 1}. ${sheet.meta.title}",
                                    fontSize = 14.sp,
                                    maxLines = 2,
                                    overflow = TextOverflow.Ellipsis,
                                    color = EsquisseColors.StationeryInk,
                                    modifier = Modifier.weight(1f),
                                )
                                IconButton(onClick = { moveBy(-1) }, enabled = index > 0, modifier = Modifier.size(48.dp)) {
                                    Icon(Icons.Default.KeyboardArrowUp, upLabel)
                                }
                                IconButton(onClick = { moveBy(1) }, enabled = index < order.lastIndex, modifier = Modifier.size(48.dp)) {
                                    Icon(Icons.Default.KeyboardArrowDown, downLabel)
                                }
                            }
                        }
                    }
                }
            }
        },
        confirmButton = { TextButton(onClick = { onSave(order.map { it.meta.id }) }) { Text(stringResource(R.string.action_save)) } },
        dismissButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.action_cancel)) } },
    )
}
