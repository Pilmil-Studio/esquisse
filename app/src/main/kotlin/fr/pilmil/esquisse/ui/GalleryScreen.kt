package fr.pilmil.esquisse.ui

import androidx.compose.foundation.gestures.detectDragGesturesAfterLongPress
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.ui.zIndex
import androidx.compose.ui.unit.IntOffset
import androidx.compose.foundation.layout.offset
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.layout.heightIn
import kotlin.math.roundToInt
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
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.Close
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
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringArrayResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.backup.CarnetBackupException
import fr.pilmil.esquisse.backup.CarnetBackupVault
import fr.pilmil.esquisse.backup.journalArchiveErrorRes
import fr.pilmil.esquisse.atelier.AtelierCapabilities
import fr.pilmil.esquisse.engine.CanvasFormats
import fr.pilmil.esquisse.engine.PaperFormat
import fr.pilmil.esquisse.engine.DeviceProfile
import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.library.CarnetEntry
import fr.pilmil.esquisse.library.CarnetMeta
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.SheetOrganizer
import fr.pilmil.esquisse.library.SheetSort
import fr.pilmil.esquisse.library.FeuilletSearchResult
import fr.pilmil.esquisse.library.GridType
import fr.pilmil.esquisse.library.searchFeuillets
import fr.pilmil.esquisse.library.PaperTint
import fr.pilmil.esquisse.library.ThumbnailService
import fr.pilmil.esquisse.prompts.PromptRoller
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

@OptIn(ExperimentalFoundationApi::class)
@Composable
fun GalleryScreen(
    carnets: List<CarnetEntry>,
    selectedCarnetId: String,
    thumbVersion: Int,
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
    onImportJournal: suspend (carnetId: String, uri: Uri) -> Result<FeuilletEntry>,
    onOpenWithPrompt: (carnetId: String, promptText: String, widthPx: Int, heightPx: Int) -> Unit,
    onExportCarnetPdf: suspend (carnet: CarnetEntry, uri: Uri) -> Boolean = { _, _ -> false },
    onSetSheetSort: (carnetId: String, sort: SheetSort) -> Unit = { _, _ -> },
    onSetSheetOrder: (carnetId: String, order: List<String>) -> Unit = { _, _ -> },
) {
    val context = LocalContext.current
    val window = LocalConfiguration.current
    val shortWindow = window.screenHeightDp < 420
    val compact = window.screenWidthDp < 420 || shortWindow
    val scope = rememberCoroutineScope()
    val dm = context.resources.displayMetrics
    val budget = remember(dm.widthPixels, dm.heightPixels) {
        MemoryBudget.measureAndCalculate(
            context = context,
            screenWidthPx = dm.widthPixels.coerceAtLeast(1920),
            screenHeightPx = dm.heightPixels.coerceAtLeast(1200),
        )
    }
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
    var pdfCarnet by remember { mutableStateOf<CarnetEntry?>(null) }
    var pdfBusy by remember { mutableStateOf(false) }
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
                pdfBusy = false
                vaultResultDialog = carnet.meta.title to (if (ok) msgPdfDone else msgPdfFailed)
            }
        }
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
                    TextButton(onClick = { showGuideDialog = true }) {
                        Text(
                            text = stringResource(R.string.learn_title),
                            color = EsquisseColors.StationeryInk,
                            maxLines = 1,
                        )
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
                                    .height(44.dp)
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
                            DropdownMenuItem(
                                text = { Text(stringResource(R.string.action_open_journal_archive), color = EsquisseColors.StationeryInk) },
                                onClick = {
                                    showImportMenu = false
                                    openJournalLauncher.launch(arrayOf("*/*"))
                                },
                            )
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
                                .height(44.dp)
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
                        onExportPdf = {
                            pdfCarnet = carnet
                            carnetPdfSaver.launch("${carnet.meta.title.ifBlank { "carnet" }}.pdf")
                        },
                    )
                }
            }

            Spacer(modifier = Modifier.height(if (shortWindow) 2.dp else 10.dp))

            // En-tête des feuillets du carnet actif
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 20.dp, vertical = if (shortWindow) 2.dp else 6.dp),
            ) {
                Text(
                    text = activeCarnet?.meta?.title ?: "",
                    color = EsquisseColors.StationeryInk,
                    fontFamily = FontFamily.Serif,
                    fontSize = 18.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f),
                )
                if (activeCarnet != null) {
                    Box {
                        val currentSortLabel = stringResource(sortLabel(activeCarnet.meta.sheetSort))
                        if (compact) {
                            IconButton(onClick = { sortMenuOpen = true }, modifier = Modifier.size(48.dp)) {
                                Icon(Icons.Default.Sort, currentSortLabel, tint = EsquisseColors.StationeryAccent)
                            }
                        } else {
                            TextButton(onClick = { sortMenuOpen = true }, modifier = Modifier.height(48.dp)) {
                                Icon(Icons.Default.Sort, null, tint = EsquisseColors.StationeryAccent, modifier = Modifier.size(18.dp))
                                Spacer(modifier = Modifier.width(4.dp))
                                Text(currentSortLabel, color = EsquisseColors.StationeryAccent, fontSize = 13.sp)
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
                                            color = if (sort == activeCarnet.meta.sheetSort) EsquisseColors.StationeryAccent else EsquisseColors.StationeryInk,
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
                    modifier = Modifier.height(48.dp),
                ) {
                    Text(
                        text = stringResource(R.string.feuillet_custom_format_chip),
                        color = EsquisseColors.StationeryAccent,
                        fontSize = 13.sp,
                        fontWeight = FontWeight.Medium,
                    )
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
            val searchResults = remember(carnets, searchQuery) {
                if (isSearching) searchFeuillets(carnets, searchQuery) else emptyList()
            }
            val displayedResults: List<FeuilletSearchResult> = if (isSearching) {
                searchResults
            } else {
                activeCarnet?.let { c -> SheetOrganizer.order(c.feuillets, c.meta.sheetSort, c.meta.sheetOrder) }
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
                        bottom = 96.dp,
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
                        val allSheets = activeCarnet?.feuillets.orEmpty()
                        FeuilletCard(
                            feuillet = feuillet,
                            branchLabel = when {
                                feuillet.meta.isVariant -> stringResource(
                                    R.string.gallery_variant_of_fmt,
                                    feuillet.meta.branchName ?: "",
                                    allSheets.firstOrNull { it.meta.id == feuillet.meta.parentId }?.meta?.title ?: "",
                                )
                                else -> SheetOrganizer.variantCount(allSheets, feuillet.meta.id).takeIf { it > 0 }?.let {
                                    pluralStringResource(R.plurals.gallery_variant_count, it, it)
                                }
                            },
                            carnetLabel = item.carnetTitle.takeIf { isSearching && it.isNotBlank() },
                            thumbVersion = thumbVersion,
                            onOpen = { onOpenFeuillet(feuillet) },
                            onRename = { feuilletToRename = feuillet },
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

        // Bouton principal « + Nouveau feuillet » : tap = format portrait écran, appui long = personnalisé
        val newSheetDesc = stringResource(R.string.feuillet_new_button)
        Surface(
            color = EsquisseColors.StationeryInk,
            shape = RoundedCornerShape(26.dp),
            shadowElevation = 4.dp,
            modifier = Modifier
                .align(Alignment.BottomEnd)
                .padding(if (shortWindow) 10.dp else 22.dp)
                .height(54.dp)
                .clip(RoundedCornerShape(26.dp))
                .combinedClickable(
                    onClick = {
                        if (activeCarnetId.isNotEmpty()) {
                            onCreateQuickFeuillet(
                                activeCarnetId,
                                defaultPortraitSize.first,
                                defaultPortraitSize.second,
                            )
                        }
                    },
                    onLongClick = { showCustomFeuilletDialog = true },
                )
                .semantics { contentDescription = newSheetDesc },
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.padding(horizontal = 20.dp),
            ) {
                Icon(
                    imageVector = Icons.Default.Add,
                    contentDescription = null,
                    tint = EsquisseColors.StationeryBg,
                )
                Text(
                    text = stringResource(R.string.feuillet_new_button),
                    color = EsquisseColors.StationeryBg,
                    fontSize = 15.sp,
                    fontWeight = FontWeight.Medium,
                )
            }
        }
    }

    // Dialogues & modales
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
                            color = EsquisseColors.StationeryAccent,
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
            message = stringResource(R.string.carnet_delete_message, carnet.meta.title),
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
            message = stringResource(R.string.feuillet_delete_message, feuillet.meta.title),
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
            onDismiss = { showCustomFeuilletDialog = false },
            onConfirm = { title, paperArgb, gridType, w, h, physicalPaper ->
                showCustomFeuilletDialog = false
                onCreateCustomFeuillet(activeCarnetId, title, paperArgb, gridType, w, h, physicalPaper)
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
    onExportPdf: () -> Unit = {},
) {
    var menuExpanded by remember { mutableStateOf(false) }
    val coverColor = Color(carnet.meta.coverColorArgb)
    val isDarkCover = coverColor.luminance() < 0.42f
    val titleColor = if (isDarkCover) Color(0xFFFAF7F2) else EsquisseColors.StationeryInk
    val subtitleColor = if (isDarkCover) Color(0xFFDED9CE) else EsquisseColors.StationeryMuted
    val borderColor = if (selected) EsquisseColors.StationeryAccent else EsquisseColors.StationeryBorder
    Surface(
        color = coverColor,
        shape = RoundedCornerShape(16.dp),
        shadowElevation = if (selected) 4.dp else 1.dp,
        modifier = Modifier
            .width(172.dp)
            .height(if (shortWindow) 56.dp else 84.dp)
            .border(if (selected) 2.5.dp else 1.dp, borderColor, RoundedCornerShape(16.dp))
            .clip(RoundedCornerShape(16.dp))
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
                        maxLines = 1,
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
    branchLabel: String? = null,
    carnetLabel: String? = null,
    thumbVersion: Int,
    onOpen: () -> Unit,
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

    Surface(
        color = EsquisseColors.StationeryCard,
        shape = RoundedCornerShape(18.dp),
        shadowElevation = 2.dp,
        modifier = Modifier
            .fillMaxWidth()
            .border(1.dp, EsquisseColors.StationeryBorder, RoundedCornerShape(18.dp))
            .clip(RoundedCornerShape(18.dp))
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
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    if (branchLabel != null) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Icon(
                                Icons.Default.CallSplit,
                                null,
                                tint = EsquisseColors.StationeryAccent,
                                modifier = Modifier.size(12.dp),
                            )
                            Spacer(modifier = Modifier.width(4.dp))
                            Text(
                                text = branchLabel,
                                color = EsquisseColors.StationeryAccent,
                                fontSize = 11.sp,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }
                    if (carnetLabel != null) {
                        Text(
                            text = carnetLabel,
                            color = EsquisseColors.StationeryMuted,
                            fontSize = 11.sp,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    } else if (feuillet.meta.gridType != GridType.NONE) {
                        Text(
                            text = gridLabel(feuillet.meta.gridType),
                            color = EsquisseColors.StationeryMuted,
                            fontSize = 11.sp,
                        )
                    }
                }
                Box {
                    IconButton(
                        onClick = { menuExpanded = true },
                        modifier = Modifier.size(44.dp),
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
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    CarnetMeta.COVER_PALETTE.forEach { argb ->
                        val selected = argb == coverColor
                        Box(
                            modifier = Modifier
                                .size(34.dp)
                                .clip(CircleShape)
                                .background(Color(argb))
                                .border(
                                    width = if (selected) 2.5.dp else 1.dp,
                                    color = if (selected) EsquisseColors.StationeryAccent else EsquisseColors.StationeryBorder,
                                    shape = CircleShape,
                                )
                                .clickable { coverColor = argb },
                        )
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
    onDismiss: () -> Unit,
    onConfirm: (
        title: String,
        paperArgb: Int,
        gridType: GridType,
        widthPx: Int,
        heightPx: Int,
        physicalPaper: PaperFormat?,
    ) -> Unit,
) {
    var title by remember { mutableStateOf(defaultTitle) }
    var paperArgb by remember { mutableIntStateOf(PaperTint.DEFAULT.argb) }
    var gridType by remember { mutableStateOf(GridType.NONE) }
    var widthText by remember { mutableStateOf(screenPortraitSize.first.toString()) }
    var heightText by remember { mutableStateOf(screenPortraitSize.second.toString()) }

    var printMode by remember { mutableStateOf(false) }
    var landscape by remember { mutableStateOf(false) }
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
    val advisedLayers = AtelierCapabilities.of(DeviceProfile.sessionClass(), budget).advisedLayerCount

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
                        landscape = !landscape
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
                                val size = CanvasFormats.screenRatio(minOf(screenPortraitSize.first, screenPortraitSize.second), tablet, landscape)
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
            }
        },
        confirmButton = {
            Button(
                enabled = fits,
                onClick = {
                    dimensions?.let { onConfirm(title, paperArgb, gridType, it.first, it.second, if (printMode) paper else null) }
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
private fun FormatPresetChip(
    label: String,
    onClick: () -> Unit,
) {
    Surface(
        color = EsquisseColors.StationerySurface,
        shape = RoundedCornerShape(4.dp),
        modifier = Modifier
            .height(34.dp)
            .border(1.dp, EsquisseColors.StationeryBorder, RoundedCornerShape(4.dp))
            .clip(RoundedCornerShape(4.dp))
            .clickable(role = Role.Button, onClick = onClick),
    ) {
        Box(
            contentAlignment = Alignment.Center,
            modifier = Modifier.padding(horizontal = 10.dp),
        ) {
            Text(text = label, color = EsquisseColors.StationeryInk, fontSize = 12.sp)
        }
    }
}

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
        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            PaperTint.entries.forEach { tint ->
                val selected = tint.argb == selectedPaperArgb
                Box(
                    modifier = Modifier
                        .size(34.dp)
                        .clip(CircleShape)
                        .background(Color(tint.argb))
                        .border(
                            width = if (selected) 2.5.dp else 1.dp,
                            color = if (selected) EsquisseColors.StationeryAccent else EsquisseColors.StationeryBorder,
                            shape = CircleShape,
                        )
                        .clickable(role = Role.RadioButton) { onSelectPaper(tint.argb) },
                )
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
                        .height(34.dp)
                        .border(1.dp, EsquisseColors.StationeryBorder, RoundedCornerShape(12.dp))
                        .clip(RoundedCornerShape(12.dp))
                        .clickable(role = Role.RadioButton) { onSelectGrid(grid) },
                ) {
                    Box(
                        contentAlignment = Alignment.Center,
                        modifier = Modifier.padding(horizontal = 10.dp),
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
    val rowPx = with(androidx.compose.ui.platform.LocalDensity.current) { 52.dp.toPx() }
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.sheet_reorder)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Text(stringResource(R.string.sheet_reorder_hint), fontSize = 12.sp, color = EsquisseColors.StationeryMuted)
                Column(modifier = Modifier.heightIn(max = 420.dp).verticalScroll(rememberScrollState())) {
                    order.forEachIndexed { index, sheet ->
                        androidx.compose.runtime.key(sheet.meta.id) {
                            val dragging = dragId == sheet.meta.id
                            val endDrag = {
                                val to = (index + (dragDy / rowPx).roundToInt()).coerceIn(0, order.size - 1)
                                if (to != index) {
                                    order = order.toMutableList().also { l -> l.add(to, l.removeAt(index)) }
                                }
                                dragId = null
                                dragDy = 0f
                            }
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                modifier = Modifier
                                    .zIndex(if (dragging) 1f else 0f)
                                    .offset { IntOffset(0, if (dragging) dragDy.roundToInt() else 0) }
                                    .fillMaxWidth()
                                    .height(52.dp)
                                    .clip(RoundedCornerShape(10.dp))
                                    .background(if (dragging) EsquisseColors.StationeryBorder else Color.Transparent)
                                    .pointerInput(sheet.meta.id) {
                                        detectDragGesturesAfterLongPress(
                                            onDragStart = { dragId = sheet.meta.id; dragDy = 0f },
                                            onDrag = { ch, amount -> ch.consume(); dragDy += amount.y },
                                            onDragEnd = { endDrag() },
                                            onDragCancel = { endDrag() },
                                        )
                                    },
                            ) {
                                Icon(
                                    Icons.Default.DragHandle,
                                    null,
                                    tint = EsquisseColors.StationeryMuted,
                                    modifier = Modifier
                                        .size(44.dp)
                                        .padding(10.dp)
                                        .pointerInput(sheet.meta.id) {
                                            detectVerticalDragGestures(
                                                onDragStart = { dragId = sheet.meta.id; dragDy = 0f },
                                                onVerticalDrag = { ch, dy -> ch.consume(); dragDy += dy },
                                                onDragEnd = { endDrag() },
                                                onDragCancel = { endDrag() },
                                            )
                                        },
                                )
                                Text(
                                    "${index + 1}. ${sheet.meta.title}",
                                    fontSize = 14.sp,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis,
                                    color = EsquisseColors.StationeryInk,
                                )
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
