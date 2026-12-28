@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class)

package fr.pilmil.esquisse.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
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
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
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
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.interop.UIKitView
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.ComposeUIViewController
import fr.pilmil.esquisse.color.BuiltInPalettes
import fr.pilmil.esquisse.engine.EsquisseConstants
import platform.Foundation.NSLocale
import platform.Foundation.preferredLanguages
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

private data class IosStrings(
    val isFrench: Boolean,
) {
    val appTitle = "Esquisse"
    val offlineBadge = if (isFrench) "Hors ligne" else "Offline"
    val newSheet = if (isFrench) "Nouveau feuillet" else "New sheet"
    val importFile = if (isFrench) "Importer" else "Import"
    val backGallery = if (isFrench) "Galerie" else "Gallery"
    val open = if (isFrench) "Ouvrir" else "Open"
    val rename = if (isFrench) "Renommer" else "Rename"
    val delete = if (isFrench) "Supprimer" else "Delete"
    val cancel = if (isFrench) "Annuler" else "Cancel"
    val create = if (isFrench) "Créer" else "Create"
    val save = if (isFrench) "Enregistrer" else "Save"
    val sheetTitle = if (isFrench) "Titre du feuillet" else "Sheet title"
    val undo = if (isFrench) "Annuler" else "Undo"
    val redo = if (isFrench) "Rétablir" else "Redo"
    val layers = if (isFrench) "Calques" else "Layers"
    val addLayer = if (isFrench) "+ Calque" else "+ Layer"
    val export = if (isFrench) "Exporter" else "Export"
    val resetView = if (isFrench) "Recentrer" else "Reset view"
    val sizeLabel = if (isFrench) "Taille" else "Size"
    val opacityLabel = if (isFrench) "Opacité" else "Opacity"
    val colorLabel = if (isFrench) "Couleur" else "Color"
    val emptyGallery = if (isFrench) "Aucun feuillet local. Créez-en un pour dessiner." else "No local sheets yet. Create one to start drawing."
    val visibleLabel = if (isFrench) "Visible" else "Show"
    val hiddenLabel = if (isFrench) "Masqué" else "Hide"
    val notebookPdf = if (isFrench) "PDF du carnet" else "Notebook PDF"
    val pressureLabel = if (isFrench) "Souplesse du stylet" else "Pencil softness"
    val smoothingLabel = if (isFrench) "Lissage" else "Smoothing"
    val defaultSheetPrefix = if (isFrench) "Feuillet" else "Sheet"

    fun brushLabel(id: Int): String = when (id) {
        EsquisseConstants.BRUSH_PENCIL -> if (isFrench) "Crayon" else "Pencil"
        EsquisseConstants.BRUSH_PEN -> if (isFrench) "Stylo" else "Pen"
        EsquisseConstants.BRUSH_BRUSH -> if (isFrench) "Pinceau" else "Brush"
        EsquisseConstants.BRUSH_MARKER -> if (isFrench) "Feutre" else "Marker"
        EsquisseConstants.BRUSH_SOFT -> if (isFrench) "Doux" else "Soft"
        EsquisseConstants.BRUSH_WATERCOLOR -> if (isFrench) "Aquarelle" else "Watercolor"
        EsquisseConstants.BRUSH_SMUDGE -> if (isFrench) "Estompe" else "Smudge"
        EsquisseConstants.BRUSH_ERASER -> if (isFrench) "Gomme" else "Eraser"
        else -> if (isFrench) "Outil" else "Tool"
    }
}

private val EsquisseColorScheme = lightColorScheme(
    primary = Color(0xFF2F4858),
    onPrimary = Color(0xFFFFFFFF),
    surface = Color(0xFFF7F4EE),
    onSurface = Color(0xFF1E1E20),
    surfaceVariant = Color(0xFFECE7DD),
    onSurfaceVariant = Color(0xFF4B4742),
)

@Composable
private fun EsquisseIosApp(
    actions: IosCanvasActions,
    state: IosUiState,
) {
    val strings = remember {
        val lang = (NSLocale.preferredLanguages.firstOrNull() as? String)?.lowercase().orEmpty()
        IosStrings(isFrench = lang.isEmpty() || lang.startsWith("fr"))
    }

    MaterialTheme(colorScheme = EsquisseColorScheme) {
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
            Column {
                Text(
                    text = strings.appTitle,
                    style = MaterialTheme.typography.headlineMedium,
                )
                Text(
                    text = strings.offlineBadge,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                OutlinedButton(
                    onClick = { actions.presentImportPicker() },
                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                ) {
                    Text(strings.importFile)
                }
                Button(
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
                shape = RoundedCornerShape(4.dp),
                color = MaterialTheme.colorScheme.surfaceVariant,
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
                Text(
                    text = strings.emptyGallery,
                    style = MaterialTheme.typography.bodyLarge,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        } else {
            LazyVerticalGrid(
                columns = GridCells.Adaptive(minSize = 240.dp),
                verticalArrangement = Arrangement.spacedBy(16.dp),
                horizontalArrangement = Arrangement.spacedBy(16.dp),
                modifier = Modifier.fillMaxSize(),
            ) {
                items(state.feuillets, key = { it.id }) { item ->
                    Card(
                        colors = CardDefaults.cardColors(
                            containerColor = MaterialTheme.colorScheme.surfaceVariant,
                        ),
                        modifier = Modifier
                            .fillMaxWidth()
                            .clickable { actions.openFeuillet(item.id) },
                    ) {
                        Column(modifier = Modifier.padding(16.dp)) {
                            Text(
                                text = item.title,
                                style = MaterialTheme.typography.titleMedium,
                            )
                            Spacer(modifier = Modifier.height(4.dp))
                            Text(
                                text = "${item.widthPx} × ${item.heightPx} px",
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                            Spacer(modifier = Modifier.height(12.dp))
                            Row(
                                horizontalArrangement = Arrangement.spacedBy(8.dp),
                                modifier = Modifier.fillMaxWidth(),
                            ) {
                                Button(
                                    onClick = { actions.openFeuillet(item.id) },
                                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                                ) {
                                    Text(strings.open)
                                }
                                OutlinedButton(
                                    onClick = { renameTarget = item },
                                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                                ) {
                                    Text(strings.rename)
                                }
                                TextButton(
                                    onClick = { actions.deleteFeuillet(item.id) },
                                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                                ) {
                                    Text(strings.delete)
                                }
                            }
                        }
                    }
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
            tonalElevation = 3.dp,
            shadowElevation = 4.dp,
            shape = RoundedCornerShape(16.dp),
            color = MaterialTheme.colorScheme.surface.copy(alpha = 0.94f),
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
                    onClick = { actions.undo() },
                    enabled = state.canUndo,
                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                ) {
                    Text(strings.undo)
                }

                OutlinedButton(
                    onClick = { actions.redo() },
                    enabled = state.canRedo,
                    modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                ) {
                    Text(strings.redo)
                }

                OutlinedButton(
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
                        onClick = { showExportMenu = true },
                        modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                    ) {
                        Text(strings.export)
                    }
                    DropdownMenu(
                        expanded = showExportMenu,
                        onDismissRequest = { showExportMenu = false },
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
                shape = RoundedCornerShape(4.dp),
                color = MaterialTheme.colorScheme.surfaceVariant,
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
                tonalElevation = 4.dp,
                shadowElevation = 6.dp,
                shape = RoundedCornerShape(14.dp),
                color = MaterialTheme.colorScheme.surface.copy(alpha = 0.96f),
                modifier = Modifier
                    .align(Alignment.TopStart)
                    .padding(start = 24.dp, top = 84.dp)
                    .widthIn(min = 260.dp, max = 320.dp),
            ) {
                Column(modifier = Modifier.padding(16.dp)) {
                    Text("${strings.sizeLabel} : ${state.brushRadiusPx.roundToInt()} px")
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
                    Text("${strings.opacityLabel} : ${(state.brushOpacity * 100f).roundToInt()} %")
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
                        fontFamily = FontFamily.Monospace,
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
                        fontFamily = FontFamily.Monospace,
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
                tonalElevation = 4.dp,
                shadowElevation = 6.dp,
                shape = RoundedCornerShape(14.dp),
                color = MaterialTheme.colorScheme.surface.copy(alpha = 0.96f),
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
                tonalElevation = 4.dp,
                shadowElevation = 6.dp,
                shape = RoundedCornerShape(16.dp),
                color = MaterialTheme.colorScheme.surface.copy(alpha = 0.96f),
                modifier = Modifier
                    .align(Alignment.CenterEnd)
                    .padding(top = 84.dp, end = 16.dp, bottom = 16.dp)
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
                            onClick = { actions.addLayer() },
                            modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                        ) {
                            Text(strings.addLayer)
                        }
                    }
                    Spacer(modifier = Modifier.height(12.dp))
                    Column(
                        verticalArrangement = Arrangement.spacedBy(8.dp),
                        modifier = Modifier
                            .weight(1f)
                            .verticalScroll(rememberScrollState()),
                    ) {
                        state.layers.asReversed().forEach { layer ->
                            val isActive = layer.active || layer.id == state.activeLayerId
                            Surface(
                                shape = RoundedCornerShape(10.dp),
                                color = if (isActive) {
                                    MaterialTheme.colorScheme.primary.copy(alpha = 0.14f)
                                } else {
                                    MaterialTheme.colorScheme.surfaceVariant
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
                                            modifier = Modifier.weight(1f),
                                        )
                                        TextButton(
                                            onClick = { actions.setLayerVisible(layer.id, !layer.visible) },
                                            modifier = Modifier.sizeIn(minWidth = 48.dp, minHeight = 48.dp),
                                        ) {
                                            Text(if (layer.visible) strings.visibleLabel else strings.hiddenLabel)
                                        }
                                        if (state.layers.size > 1) {
                                            TextButton(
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
                        }
                    }
                }
            }
        }
    }
}
