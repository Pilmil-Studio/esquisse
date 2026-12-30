@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class)

package fr.pilmil.esquisse.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.sizeIn
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Shapes
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Stable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.interop.UIKitView
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.ComposeUIViewController
import fr.pilmil.esquisse.color.BuiltInPalettes
import fr.pilmil.esquisse.engine.EsquisseConstants
import platform.Foundation.NSBundle
import platform.UIKit.UIView
import platform.UIKit.UIViewController
import kotlin.math.roundToInt

/** Résumé d'un feuillet local affiché dans la galerie iPadOS. */
data class IosFeuilletItem(
    val id: String,
    val carnetId: String,
    val title: String,
    val widthPx: Int,
    val heightPx: Int,
    val updatedAtMs: Long,
    val dirPath: String,
)

/** Résumé d'un calque dans le panneau Calques. */
data class IosLayerItem(
    val id: Int,
    val name: String,
    val opacity: Float,
    val visible: Boolean,
    val active: Boolean,
)

/** État réactif partagé entre l'hôte Swift (`MetalCanvasView`, `PlatformIos`) et l'UI Compose. */
@Stable
class IosUiState {
    var feuillets by mutableStateOf<List<IosFeuilletItem>>(emptyList())
    var activeFeuillet by mutableStateOf<IosFeuilletItem?>(null)
    var layers by mutableStateOf<List<IosLayerItem>>(emptyList())
    var activeLayerId by mutableStateOf(0)
    var canUndo by mutableStateOf(false)
    var canRedo by mutableStateOf(false)
    var activeBrushId by mutableStateOf(EsquisseConstants.BRUSH_PENCIL)
    var brushRadiusPx by mutableStateOf(12f)
    var brushOpacity by mutableStateOf(0.95f)
    var brushColorArgb by mutableStateOf(0xFF1E1E20.toInt())
    var statusMessage by mutableStateOf<String?>(null)
    /** Réponse à la pression : 0,5 linéaire, au-dessus plus souple, au-dessous plus ferme. */
    var pressureResponse by mutableStateOf(0.5f)
    var smoothing by mutableStateOf(0f)
}

/** Contrat d'actions exécutées côté Swift/Metal sur le thread principal. */
interface IosCanvasActions {
    fun createCanvasView(): UIView
    fun listFeuillets(): List<IosFeuilletItem>
    fun createFeuillet(title: String, widthPx: Int, heightPx: Int): IosFeuilletItem?
    fun openFeuillet(feuilletId: String)
    fun renameFeuillet(feuilletId: String, newTitle: String)
    fun deleteFeuillet(feuilletId: String)
    fun setBrush(brushId: Int, radiusPx: Float, opacity: Float, colorArgb: Int)
    fun undo()
    fun redo()
    fun resetView()
    fun addLayer()
    fun removeLayer(layerId: Int)
    fun setActiveLayer(layerId: Int)
    fun setLayerVisible(layerId: Int, visible: Boolean)
    fun setLayerOpacity(layerId: Int, opacity: Float)
    fun exportCurrent(format: String)
    fun presentImportPicker()
    fun checkpoint()
    fun setPencilSettings(pressureResponse: Float, smoothing: Float)
}

private class NoOpIosCanvasActions(
    private val createMetalCanvasView: () -> UIView,
) : IosCanvasActions {
    override fun createCanvasView(): UIView = createMetalCanvasView()
    override fun listFeuillets(): List<IosFeuilletItem> = emptyList()
    override fun createFeuillet(title: String, widthPx: Int, heightPx: Int): IosFeuilletItem? = null
    override fun openFeuillet(feuilletId: String) = Unit
    override fun renameFeuillet(feuilletId: String, newTitle: String) = Unit
    override fun deleteFeuillet(feuilletId: String) = Unit
    override fun setBrush(brushId: Int, radiusPx: Float, opacity: Float, colorArgb: Int) = Unit
    override fun undo() = Unit
    override fun redo() = Unit
    override fun resetView() = Unit
    override fun addLayer() = Unit
    override fun removeLayer(layerId: Int) = Unit
    override fun setActiveLayer(layerId: Int) = Unit
    override fun setLayerVisible(layerId: Int, visible: Boolean) = Unit
    override fun setLayerOpacity(layerId: Int, opacity: Float) = Unit
    override fun exportCurrent(format: String) = Unit
    override fun presentImportPicker() = Unit
    override fun checkpoint() = Unit
    override fun setPencilSettings(pressureResponse: Float, smoothing: Float) = Unit
}

/**
 * Point d'entrée Compose Multiplatform conservé pour compatibilité ascendante : ouvre directement la toile.
 */
fun MainViewController(
    createMetalCanvasView: () -> UIView,
): UIViewController {
    val state = IosUiState().apply {
        activeFeuillet = IosFeuilletItem(
            id = "feuillet-1",
            carnetId = "carnet-defaut",
            title = "Feuillet 1",
            widthPx = 2048,
            heightPx = 2048,
            updatedAtMs = 0L,
            dirPath = "",
        )
    }
    return MainViewController(actions = NoOpIosCanvasActions(createMetalCanvasView), state = state)
}

/**
 * Point d'entrée complet iPadOS (Galerie + Toile Metal + Brosses + Couleurs + Calques + Exports).
 */
fun MainViewController(
    actions: IosCanvasActions,
    state: IosUiState,
): UIViewController = ComposeUIViewController {
    EsquisseIosApp(actions = actions, state = state)
}

@Composable
fun EsquisseIosRoot(
    createMetalCanvasView: () -> UIView,
) {
    val actions = remember(createMetalCanvasView) { NoOpIosCanvasActions(createMetalCanvasView) }
    val state = remember {
        IosUiState().apply {
            activeFeuillet = IosFeuilletItem(
                id = "feuillet-1",
                carnetId = "carnet-defaut",
                title = "Feuillet 1",
                widthPx = 2048,
                heightPx = 2048,
                updatedAtMs = 0L,
                dirPath = "",
            )
        }
    }
    EsquisseIosApp(actions = actions, state = state)
}

/** Textes lus dans les `Localizable.strings` de l'application hôte (fr, en). */
private class IosStrings {
    val appTitle = "Esquisse"
    val newSheet = localized("compose.newSheet")
    val importFile = localized("compose.importFile")
    val backGallery = localized("compose.backGallery")
    val open = localized("compose.open")
    val rename = localized("compose.rename")
    val delete = localized("compose.delete")
    val cancel = localized("compose.cancel")
    val create = localized("compose.create")
    val save = localized("compose.save")
    val sheetTitle = localized("compose.sheetTitle")
    val undo = localized("compose.undo")
    val redo = localized("compose.redo")
    val layers = localized("compose.layers")
    val addLayer = localized("compose.addLayer")
    val export = localized("compose.export")
    val resetView = localized("compose.resetView")
    val sizeLabel = localized("compose.sizeLabel")
    val opacityLabel = localized("compose.opacityLabel")
    val colorLabel = localized("compose.colorLabel")
    val emptyGallery = localized("compose.emptyGallery")
    val visibleLabel = localized("compose.visibleLabel")
    val hiddenLabel = localized("compose.hiddenLabel")
    val notebookPdf = localized("compose.notebookPdf")
    val pressureLabel = localized("compose.pressureLabel")
    val smoothingLabel = localized("compose.smoothingLabel")
    val defaultSheetPrefix = localized("compose.defaultSheetPrefix")

    fun brushLabel(id: Int): String = localized("brush.$id")
}

private fun localized(key: String): String = NSBundle.mainBundle.localizedStringForKey(key, value = null, table = null)

/** Encre sur papier, inversées en apparence sombre ; mêmes valeurs que `Theme.swift`. */
private val Ink = Color(0xFF141413)
private val Paper = Color(0xFFF9F8F6)
private val InkDark = Color(0xFFF2F0EB)
private val PaperDark = Color(0xFF111110)
private val Accent = Color(0xFF2F4858)
private val AccentDark = Color(0xFF9DB8C9)

private val LightColors = lightColorScheme(
    primary = Accent,
    onPrimary = Paper,
    secondaryContainer = Accent,
    onSecondaryContainer = Paper,
    surface = Paper,
    onSurface = Ink,
    surfaceVariant = Paper,
    onSurfaceVariant = Ink,
    surfaceContainer = Paper,
    surfaceContainerHigh = Paper,
    surfaceContainerHighest = Paper,
    outline = Ink.copy(alpha = 0.18f),
    outlineVariant = Ink.copy(alpha = 0.18f),
)

private val DarkColors = darkColorScheme(
    primary = AccentDark,
    onPrimary = PaperDark,
    secondaryContainer = AccentDark,
    onSecondaryContainer = PaperDark,
    surface = PaperDark,
    onSurface = InkDark,
    surfaceVariant = PaperDark,
    onSurfaceVariant = InkDark,
    surfaceContainer = PaperDark,
    surfaceContainerHigh = PaperDark,
    surfaceContainerHighest = PaperDark,
    outline = InkDark.copy(alpha = 0.18f),
    outlineVariant = InkDark.copy(alpha = 0.18f),
)

private val ControlShape = RoundedCornerShape(4.dp)
private val AppShapes = Shapes(
    extraSmall = ControlShape,
    small = ControlShape,
    medium = ControlShape,
    large = ControlShape,
    extraLarge = ControlShape,
)

@Composable
private fun panelBorder() = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)

@Composable
private fun EsquisseIosApp(
    actions: IosCanvasActions,
    state: IosUiState,
) {
    val strings = remember { IosStrings() }

    MaterialTheme(
        colorScheme = if (isSystemInDarkTheme()) DarkColors else LightColors,
        shapes = AppShapes,
        typography = PilmilTypography,
    ) {
        Surface(
            modifier = Modifier.fillMaxSize(),
            color = MaterialTheme.colorScheme.surface,
        ) {
            val active = state.activeFeuillet
            if (active == null) {
                GalleryScreen(actions = actions, state = state, strings = strings)
            } else {
                CanvasWorkspaceScreen(
                    actions = actions,
                    state = state,
                    activeFeuillet = active,
                    strings = strings,
                )
            }
        }
    }
}

@Composable
private fun GalleryScreen(
    actions: IosCanvasActions,
    state: IosUiState,
    strings: IosStrings,
) {
    var showCreateDialog by remember { mutableStateOf(false) }
    var renameTarget by remember { mutableStateOf<IosFeuilletItem?>(null) }

    Column(
        modifier = Modifier
            .fillMaxSize()
            .padding(24.dp),
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween,
        ) {
            Text(
                text = strings.appTitle,
                style = MaterialTheme.typography.headlineMedium,
            )
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                OutlinedButton(
                    shape = ControlShape,
                    onClick = { actions.presentImportPicker() },
                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                ) {
                    Text(strings.importFile)
                }
                Button(
                    shape = ControlShape,
                    onClick = { showCreateDialog = true },
                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                ) {
                    Text(strings.newSheet)
                }
            }
        }

        state.statusMessage?.let { msg ->
            Spacer(modifier = Modifier.height(12.dp))
            Surface(
                shape = ControlShape,
                color = MaterialTheme.colorScheme.surface,
                border = panelBorder(),
                modifier = Modifier.fillMaxWidth().clickable { state.statusMessage = null },
            ) {
                Text(
                    text = msg,
                    modifier = Modifier.padding(12.dp),
                    style = MaterialTheme.typography.bodyMedium,
                )
            }
        }

        Spacer(modifier = Modifier.height(20.dp))

        if (state.feuillets.isEmpty()) {
            Box(
                modifier = Modifier.fillMaxSize(),
                contentAlignment = Alignment.Center,
            ) {
                Column(
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    Text(
                        text = strings.emptyGallery,
                        style = MaterialTheme.typography.bodyLarge,
                    )
                    OutlinedButton(
                        onClick = { showCreateDialog = true },
                        shape = ControlShape,
                        modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                    ) {
                        Text(strings.newSheet)
                    }
                }
            }
        } else {
            LazyColumn(
                contentPadding = PaddingValues(bottom = 72.dp),
                modifier = Modifier.fillMaxSize(),
            ) {
                items(state.feuillets, key = { it.id }) { item ->
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        modifier = Modifier
                            .fillMaxWidth()
                            .clickable { actions.openFeuillet(item.id) }
                            .padding(vertical = 12.dp),
                    ) {
                        Column(modifier = Modifier.weight(1f)) {
                            Text(
                                text = item.title,
                                style = MaterialTheme.typography.titleMedium,
                            )
                            Text(
                                text = "${item.widthPx} × ${item.heightPx} px",
                                style = MaterialTheme.typography.bodySmall,
                                fontFamily = PilmilMono,
                            )
                        }
                        Button(
                            onClick = { actions.openFeuillet(item.id) },
                            shape = ControlShape,
                            modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                        ) {
                            Text(strings.open)
                        }
                        OutlinedButton(
                            onClick = { renameTarget = item },
                            shape = ControlShape,
                            modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                        ) {
                            Text(strings.rename)
                        }
                        TextButton(
                            onClick = { actions.deleteFeuillet(item.id) },
                            shape = ControlShape,
                            modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                        ) {
                            Text(strings.delete)
                        }
                    }
                    HorizontalDivider(thickness = 1.dp)
                }
            }
        }
    }

    if (showCreateDialog) {
        var title by remember { mutableStateOf("${strings.defaultSheetPrefix} ${state.feuillets.size + 1}") }
        AlertDialog(
            onDismissRequest = { showCreateDialog = false },
            title = { Text(strings.newSheet) },
            text = {
                OutlinedTextField(
                    value = title,
                    onValueChange = { title = it },
                    label = { Text(strings.sheetTitle) },
                    singleLine = true,
                )
            },
            confirmButton = {
                Button(
                    shape = ControlShape,
                    onClick = {
                        showCreateDialog = false
                        val created = actions.createFeuillet(title.trim().ifEmpty { strings.defaultSheetPrefix }, 2048, 2048)
                        if (created != null) {
                            actions.openFeuillet(created.id)
                        }
                    },
                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                ) {
                    Text(strings.create)
                }
            },
            dismissButton = {
                TextButton(
                    shape = ControlShape,
                    onClick = { showCreateDialog = false },
                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                ) {
                    Text(strings.cancel)
                }
            },
        )
    }

    renameTarget?.let { target ->
        var newTitle by remember(target.id) { mutableStateOf(target.title) }
        AlertDialog(
            onDismissRequest = { renameTarget = null },
            title = { Text(strings.rename) },
            text = {
                OutlinedTextField(
                    value = newTitle,
                    onValueChange = { newTitle = it },
                    label = { Text(strings.sheetTitle) },
                    singleLine = true,
                )
            },
            confirmButton = {
                Button(
                    shape = ControlShape,
                    onClick = {
                        val trimmed = newTitle.trim()
                        if (trimmed.isNotEmpty()) {
                            actions.renameFeuillet(target.id, trimmed)
                        }
                        renameTarget = null
                    },
                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                ) {
                    Text(strings.save)
                }
            },
            dismissButton = {
                TextButton(
                    shape = ControlShape,
                    onClick = { renameTarget = null },
                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                ) {
                    Text(strings.cancel)
                }
            },
        )
    }
}

@Composable
private fun CanvasWorkspaceScreen(
    actions: IosCanvasActions,
    state: IosUiState,
    activeFeuillet: IosFeuilletItem,
    strings: IosStrings,
) {
    var showBrushPopover by remember { mutableStateOf(false) }
    var showColorPopover by remember { mutableStateOf(false) }
    var showLayersPanel by remember { mutableStateOf(false) }
    var showExportMenu by remember { mutableStateOf(false) }

    val quickBrushes = remember {
        listOf(
            EsquisseConstants.BRUSH_PENCIL,
            EsquisseConstants.BRUSH_PEN,
            EsquisseConstants.BRUSH_BRUSH,
            EsquisseConstants.BRUSH_MARKER,
            EsquisseConstants.BRUSH_SOFT,
            EsquisseConstants.BRUSH_WATERCOLOR,
            EsquisseConstants.BRUSH_SMUDGE,
            EsquisseConstants.BRUSH_ERASER,
        )
    }

    Box(modifier = Modifier.fillMaxSize()) {
        UIKitView(
            factory = { actions.createCanvasView() },
            modifier = Modifier.fillMaxSize(),
        )

        // Barre d'outils supérieure sobre (cibles tactiles >= 48 pt).
        Surface(
            tonalElevation = 0.dp,
            shadowElevation = 0.dp,
            shape = RectangleShape,
            color = MaterialTheme.colorScheme.surface,
            border = panelBorder(),
            modifier = Modifier
                .align(Alignment.TopCenter)
                .padding(horizontal = 16.dp, vertical = 12.dp),
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier
                    .horizontalScroll(rememberScrollState())
                    .padding(horizontal = 12.dp, vertical = 6.dp),
            ) {
                OutlinedButton(
                    shape = ControlShape,
                    onClick = {
                        actions.checkpoint()
                        state.activeFeuillet = null
                        state.feuillets = actions.listFeuillets()
                    },
                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                ) {
                    Text(strings.backGallery)
                }

                Text(
                    text = activeFeuillet.title,
                    style = MaterialTheme.typography.titleSmall,
                    modifier = Modifier.padding(horizontal = 6.dp),
                )

                quickBrushes.forEach { brushId ->
                    val selected = state.activeBrushId == brushId
                    FilterChip(
                        selected = selected,
                        onClick = {
                            state.activeBrushId = brushId
                            actions.setBrush(
                                brushId = brushId,
                                radiusPx = state.brushRadiusPx,
                                opacity = state.brushOpacity,
                                colorArgb = state.brushColorArgb,
                            )
                            if (selected) {
                                showBrushPopover = !showBrushPopover
                            }
                        },
                        label = { Text(strings.brushLabel(brushId)) },
                        modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                    )
                }

                // Pastille couleur (>= 48 pt)
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .sizeIn(minWidth = 48.dp, minHeight = 48.dp)
                        .clickable {
                            showColorPopover = !showColorPopover
                            showBrushPopover = false
                        },
                ) {
                    Box(
                        modifier = Modifier
                            .size(32.dp)
                            .clip(CircleShape)
                            .background(Color(state.brushColorArgb))
                            .border(2.dp, MaterialTheme.colorScheme.onSurface, CircleShape),
                    )
                }

                OutlinedButton(
                    shape = ControlShape,
                    onClick = { actions.undo() },
                    enabled = state.canUndo,
                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                ) {
                    Text(strings.undo)
                }

                OutlinedButton(
                    shape = ControlShape,
                    onClick = { actions.redo() },
                    enabled = state.canRedo,
                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                ) {
                    Text(strings.redo)
                }

                OutlinedButton(
                    shape = ControlShape,
                    onClick = { actions.resetView() },
                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                ) {
                    Text(strings.resetView)
                }

                FilterChip(
                    selected = showLayersPanel,
                    onClick = { showLayersPanel = !showLayersPanel },
                    label = { Text(strings.layers) },
                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                )

                Box {
                    Button(
                        shape = ControlShape,
                        onClick = { showExportMenu = true },
                        modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                    ) {
                        Text(strings.export)
                    }
                    DropdownMenu(
                        expanded = showExportMenu,
                        onDismissRequest = { showExportMenu = false },
                        shape = RectangleShape,
                        tonalElevation = 0.dp,
                        shadowElevation = 0.dp,
                        border = panelBorder(),
                    ) {
                        listOf("png" to "PNG", "jpg" to "JPG", "ora" to "ORA", "psd" to "PSD", "pdf" to "PDF", "pdf-carnet" to strings.notebookPdf, "mp4" to "Timelapse MP4")
                            .forEach { (fmt, label) ->
                                DropdownMenuItem(
                                    text = { Text(label) },
                                    onClick = {
                                        showExportMenu = false
                                        actions.exportCurrent(fmt)
                                    },
                                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                                )
                            }
                        HorizontalDivider()
                        DropdownMenuItem(
                            text = { Text(strings.importFile) },
                            onClick = {
                                showExportMenu = false
                                actions.presentImportPicker()
                            },
                            modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                        )
                    }
                }
            }
        }

        state.statusMessage?.let { msg ->
            Surface(
                shape = ControlShape,
                color = MaterialTheme.colorScheme.surface,
                border = panelBorder(),
                modifier = Modifier
                    // Au-dessus de la barre d'outils SwiftUI.
                    .align(Alignment.BottomCenter)
                    .padding(start = 24.dp, end = 24.dp, bottom = 96.dp)
                    .sizeIn(minHeight = 48.dp)
                    .clickable { state.statusMessage = null },
            ) {
                Text(
                    text = msg,
                    modifier = Modifier.padding(12.dp),
                    style = MaterialTheme.typography.bodyMedium,
                )
            }
        }

        // Réglages taille / opacité de brosse
        if (showBrushPopover) {
            Surface(
                tonalElevation = 0.dp,
                shadowElevation = 0.dp,
                shape = RectangleShape,
                color = MaterialTheme.colorScheme.surface,
                border = panelBorder(),
                modifier = Modifier
                    .align(Alignment.TopStart)
                    .padding(start = 24.dp, top = 84.dp)
                    .widthIn(min = 260.dp, max = 320.dp),
            ) {
                Column(modifier = Modifier.padding(16.dp)) {
                    Text("${strings.sizeLabel} : ${state.brushRadiusPx.roundToInt()} px", fontFamily = PilmilMono)
                    Slider(
                        value = BrushSizeScale.sizeToFraction(state.brushRadiusPx, 2f, 96f),
                        onValueChange = { frac ->
                            val r = BrushSizeScale.fractionToSize(frac, 2f, 96f)
                            state.brushRadiusPx = r
                            actions.setBrush(state.activeBrushId, r, state.brushOpacity, state.brushColorArgb)
                        },
                        modifier = Modifier.sizeIn(minHeight = 48.dp),
                    )
                    Spacer(modifier = Modifier.height(8.dp))
                    Text("${strings.opacityLabel} : ${(state.brushOpacity * 100f).roundToInt()} %", fontFamily = PilmilMono)
                    Slider(
                        value = state.brushOpacity,
                        onValueChange = { op ->
                            state.brushOpacity = op
                            actions.setBrush(state.activeBrushId, state.brushRadiusPx, op, state.brushColorArgb)
                        },
                        valueRange = 0.05f..1f,
                        modifier = Modifier.sizeIn(minHeight = 48.dp),
                    )
                    Spacer(modifier = Modifier.height(8.dp))
                    Text(
                        "${strings.pressureLabel} : ${(state.pressureResponse * 100f).roundToInt()} %",
                        fontFamily = PilmilMono,
                    )
                    Slider(
                        value = state.pressureResponse,
                        onValueChange = { actions.setPencilSettings(it, state.smoothing) },
                        valueRange = 0.2f..0.8f,
                        modifier = Modifier.sizeIn(minHeight = 48.dp),
                    )
                    Spacer(modifier = Modifier.height(8.dp))
                    Text(
                        "${strings.smoothingLabel} : ${(state.smoothing * 100f).roundToInt()} %",
                        fontFamily = PilmilMono,
                    )
                    Slider(
                        value = state.smoothing,
                        onValueChange = { actions.setPencilSettings(state.pressureResponse, it) },
                        valueRange = 0f..1f,
                        modifier = Modifier.sizeIn(minHeight = 48.dp),
                    )
                }
            }
        }

        // Sélecteur de couleurs hors ligne (palettes intégrées)
        if (showColorPopover) {
            Surface(
                tonalElevation = 0.dp,
                shadowElevation = 0.dp,
                shape = RectangleShape,
                color = MaterialTheme.colorScheme.surface,
                border = panelBorder(),
                modifier = Modifier
                    .align(Alignment.TopEnd)
                    .padding(end = 24.dp, top = 84.dp)
                    .widthIn(min = 260.dp, max = 340.dp),
            ) {
                Column(
                    verticalArrangement = Arrangement.spacedBy(10.dp),
                    modifier = Modifier.padding(16.dp),
                ) {
                    Text(strings.colorLabel, style = MaterialTheme.typography.titleSmall)
                    BuiltInPalettes.ALL.forEach { palette ->
                        Row(
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                            modifier = Modifier.horizontalScroll(rememberScrollState()),
                        ) {
                            palette.colors.forEach { argb ->
                                val selected = state.brushColorArgb == argb
                                Box(
                                    contentAlignment = Alignment.Center,
                                    modifier = Modifier
                                        .sizeIn(minWidth = 48.dp, minHeight = 48.dp)
                                        .clickable {
                                            state.brushColorArgb = argb
                                            actions.setBrush(
                                                state.activeBrushId,
                                                state.brushRadiusPx,
                                                state.brushOpacity,
                                                argb,
                                            )
                                        },
                                ) {
                                    Box(
                                        modifier = Modifier
                                            .size(34.dp)
                                            .clip(CircleShape)
                                            .background(Color(argb))
                                            .border(
                                                width = if (selected) 3.dp else 1.dp,
                                                color = if (selected) MaterialTheme.colorScheme.primary else Color.Black.copy(alpha = 0.25f),
                                                shape = CircleShape,
                                            ),
                                    )
                                }
                            }
                        }
                    }
                }
            }
        }

        // Panneau latéral Calques
        if (showLayersPanel) {
            Surface(
                tonalElevation = 0.dp,
                shadowElevation = 0.dp,
                shape = RectangleShape,
                color = MaterialTheme.colorScheme.surface,
                border = panelBorder(),
                modifier = Modifier
                    .align(Alignment.CenterEnd)
                    // La barre d'outils SwiftUI occupe le bas de l'écran.
                    .padding(top = 84.dp, end = 16.dp, bottom = 96.dp)
                    .width(280.dp)
                    .fillMaxHeight(0.75f),
            ) {
                Column(modifier = Modifier.padding(16.dp)) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(strings.layers, style = MaterialTheme.typography.titleMedium)
                        Button(
                            shape = ControlShape,
                            onClick = { actions.addLayer() },
                            modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                        ) {
                            Text(strings.addLayer)
                        }
                    }
                    Spacer(modifier = Modifier.height(12.dp))
                    HorizontalDivider(thickness = 1.dp)
                    Column(
                        modifier = Modifier
                            .weight(1f)
                            .verticalScroll(rememberScrollState()),
                    ) {
                        state.layers.asReversed().forEach { layer ->
                            val isActive = layer.active || layer.id == state.activeLayerId
                            Surface(
                                color = if (isActive) {
                                    MaterialTheme.colorScheme.primary.copy(alpha = 0.14f)
                                } else {
                                    MaterialTheme.colorScheme.surface
                                },
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .clickable { actions.setActiveLayer(layer.id) },
                            ) {
                                Column(modifier = Modifier.padding(10.dp)) {
                                    Row(
                                        verticalAlignment = Alignment.CenterVertically,
                                        horizontalArrangement = Arrangement.SpaceBetween,
                                        modifier = Modifier.fillMaxWidth(),
                                    ) {
                                        Text(
                                            text = layer.name.ifBlank { "${strings.layers} ${layer.id}" },
                                            style = MaterialTheme.typography.bodyMedium,
                                            // Nom de secours : il porte le numéro du calque.
                                            fontFamily = if (layer.name.isBlank()) PilmilMono else null,
                                            modifier = Modifier.weight(1f),
                                        )
                                        TextButton(
                                            shape = ControlShape,
                                            onClick = { actions.setLayerVisible(layer.id, !layer.visible) },
                                            modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                                        ) {
                                            Text(if (layer.visible) strings.visibleLabel else strings.hiddenLabel)
                                        }
                                        if (state.layers.size > 1) {
                                            TextButton(
                                                shape = ControlShape,
                                                onClick = { actions.removeLayer(layer.id) },
                                                modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                                            ) {
                                                Text("×")
                                            }
                                        }
                                    }
                                    Slider(
                                        value = layer.opacity,
                                        onValueChange = { actions.setLayerOpacity(layer.id, it) },
                                        valueRange = 0f..1f,
                                        modifier = Modifier.sizeIn(minHeight = 48.dp),
                                    )
                                }
                            }
                            HorizontalDivider(thickness = 1.dp)
                        }
                    }
                }
            }
        }
    }
}
