package fr.pilmil.esquisse.ui

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGesturesAfterLongPress
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.KeyboardArrowRight
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.Build
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.Delete
import androidx.compose.material.icons.filled.KeyboardArrowDown
import androidx.compose.material.icons.filled.Lock
import androidx.compose.material.icons.filled.MoreVert
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Slider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TextField
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.ProgressBarRangeInfo
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.progressBarRangeInfo
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.setProgress
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.zIndex
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierCapabilities
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.BlendFamily
import fr.pilmil.esquisse.atelier.BlendModeFamilies
import fr.pilmil.esquisse.atelier.DisplayOptions
import fr.pilmil.esquisse.atelier.ExportFormat
import fr.pilmil.esquisse.atelier.FillSettings
import fr.pilmil.esquisse.atelier.LayerEyeState
import fr.pilmil.esquisse.atelier.LayerListModel
import fr.pilmil.esquisse.atelier.LayerRowMath
import fr.pilmil.esquisse.atelier.LayerTreeRow
import fr.pilmil.esquisse.atelier.MaskModel
import fr.pilmil.esquisse.atelier.PerspectiveGuideState
import fr.pilmil.esquisse.atelier.WorkspaceMode
import fr.pilmil.esquisse.engine.EngineLayer
import fr.pilmil.esquisse.engine.EngineNode
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.library.LayerFolder
import fr.pilmil.esquisse.library.PaperTexture
import fr.pilmil.esquisse.library.PaperTint
import fr.pilmil.esquisse.ui.workspace.AtelierTab
import fr.pilmil.esquisse.ui.workspace.WorkspacePrototypeEntry
import kotlin.math.roundToInt

/** Callbacks de l'onglet Outils/Fichiers qui demandent un sélecteur système ou un état de l'écran. */
class AtelierActions(
    val onPickPhoto: (extractLine: Boolean) -> Unit,
    val onImportDocument: () -> Unit,
    val onExportPdf: () -> Unit,
    val onExportTimelapse: () -> Unit,
    val onArchiveJournal: () -> Unit,
    val onToggleHistory: () -> Unit,
    val onStartFreeSketch: (minutes: Int) -> Unit,
    val onResetView: () -> Unit,
    /** Entre dans le mode Sélection, ou en sort s'il est déjà actif. */
    val onToggleSelection: () -> Unit = {},
    /** Ouvre le sélecteur d'images pour l'image de référence flottante. */
    val onOpenReference: () -> Unit = {},
    /** Ouvre ou ferme le mode animation image par image. */
    val onToggleAnimation: () -> Unit = {},
    /** Ouvre l'outil Texte sur la toile. */
    val onOpenTextTool: () -> Unit = {},
    /** PDF de ce feuillet seul (le PDF du carnet entier reste à côté, et dans le menu du carnet de la galerie). */
    val onExportSheetPdf: () -> Unit = {},
    /** Exports de preuve d'authenticité ; chacun referme le popover. */
    val proof: ProvenanceLaunchersState? = null,
    /** Ouvre le panneau des innovations Atelier (rétroviseur, menu radial, étude chronométrée, palette). */
    val onOpenInnovations: () -> Unit = {},
    /** Importe un fichier SVG comme nouveau calque vectoriel dans ce feuillet. */
    val onImportSvgLayer: () -> Unit = {},
    val onMergePeer: () -> Unit = {},
    /** Ouvre l'éditeur de courbes Bézier sur un calque vectoriel et referme le popover. */
    val onEditVector: (layerId: Int) -> Unit = {},
    /** Sélectionne les pixels opaques (alpha >= 128) du calque donné et active le mode Sélection. */
    val onSelectLayerPixels: (layerId: Int) -> Unit = {},
)

/**
 * Popover Atelier (`specs/design-system.md` §2.2) : Calques, Outils, Toile, Fichiers.
 * Les réglages d'entrée (stylet, paume, corde tirée…) sont dans [SettingsPopover].
 */
@Composable
fun AtelierPopover(
    controller: AtelierController,
    paperArgb: Int,
    onPaperChange: (Int) -> Unit,
    fillActive: Boolean,
    fillSettings: FillSettings,
    onFillActive: (Boolean) -> Unit,
    onFillSettings: (FillSettings) -> Unit,
    historyOpen: Boolean,
    actions: AtelierActions,
    onOpenSettings: () -> Unit,
    modifier: Modifier = Modifier,
    selectionActive: Boolean = false,
    perspective: PerspectiveGuideState = PerspectiveGuideState(),
    onPerspectiveChange: (PerspectiveGuideState) -> Unit = {},
    onResetPerspective: () -> Unit = {},
    shapeGuide: ShapeGuideState = ShapeGuideState(),
    onShapeGuideChange: (ShapeGuideState) -> Unit = {},
    pickerLayerOnly: Boolean = false,
    onPickerLayerOnlyChange: (Boolean) -> Unit = {},
    activeColorArgb: Int = 0xFF2B2B2E.toInt(),
    gradientType: Int? = null,
    gradientUseSecondColor: Boolean = false,
    onGradientSecondColorChange: (Boolean) -> Unit = {},
    onGradientMode: (Int?) -> Unit = {},
    liquifyActive: Boolean = false,
    onToggleLiquify: () -> Unit = {},
    layersRequest: Int = 0,
    stabilizationPct: Float = 0f,
    onStabilizationChange: (Float) -> Unit = {},
    quickShape: Boolean = true,
    onQuickShapeChange: (Boolean) -> Unit = {},
    capabilities: AtelierCapabilities? = null,
) {
    val tabs = AtelierTab.visibleIn(WorkspaceMode.ATELIER)
    var tab by rememberSaveable(layersRequest) { mutableStateOf(tabs.first()) }
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(20.dp),
        tonalElevation = 6.dp,
        modifier = modifier.studioPanel(340.dp, RoundedCornerShape(20.dp)),
    ) {
        Column(modifier = Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            val large = largeText()
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(4.dp),
                modifier = if (large) Modifier.horizontalScroll(rememberScrollState()) else Modifier,
            ) {
                tabs.forEach { entry ->
                    AtelierTabButton(
                        label = stringResource(entry.labelRes()),
                        icon = entry.icon(),
                        selected = tab == entry,
                        modifier = if (large) Modifier.widthIn(min = 64.dp) else Modifier.weight(1f),
                    ) { tab = entry }
                }
                IconButton(onClick = onOpenSettings, modifier = Modifier.size(48.dp)) {
                    Icon(
                        Icons.Default.Settings,
                        contentDescription = stringResource(R.string.atelier_settings),
                        tint = EsquisseColors.StudioPaperDefault,
                    )
                }
            }
            Column(
                modifier = Modifier
                    .studioPanelHeight(460.dp)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                when (tab) {
                    AtelierTab.LAYERS -> LayersTab(
                        controller = controller,
                        capabilities = capabilities,
                        onEditVector = actions.onEditVector,
                        onSelectLayerPixels = actions.onSelectLayerPixels,
                    )
                    AtelierTab.TOOLS -> ToolsTab(
                        controller = controller,
                        fillActive = fillActive,
                        fill = fillSettings,
                        onFillActive = onFillActive,
                        onFill = onFillSettings,
                        historyOpen = historyOpen,
                        actions = actions,
                        selectionActive = selectionActive,
                        activeColorArgb = activeColorArgb,
                        gradientType = gradientType,
                        gradientUseSecondColor = gradientUseSecondColor,
                        onGradientSecondColorChange = onGradientSecondColorChange,
                        onGradientMode = onGradientMode,
                        liquifyActive = liquifyActive,
                        onToggleLiquify = onToggleLiquify,
                        pickerLayerOnly = pickerLayerOnly,
                        onPickerLayerOnlyChange = onPickerLayerOnlyChange,
                    )
                    AtelierTab.CANVAS -> CanvasTab(
                        controller,
                        paperArgb,
                        onPaperChange,
                        actions.onResetView,
                        perspective,
                        onPerspectiveChange,
                        onResetPerspective,
                        shapeGuide,
                        onShapeGuideChange,
                        stabilizationPct,
                        onStabilizationChange,
                        quickShape,
                        onQuickShapeChange,
                    )
                    AtelierTab.FILES -> FilesTab(controller, actions)
                }
            }
        }
    }
}

private fun AtelierTab.labelRes(): Int = when (this) {
    AtelierTab.LAYERS -> R.string.atelier_tab_layers
    AtelierTab.TOOLS -> R.string.atelier_tab_tools
    AtelierTab.CANVAS -> R.string.atelier_tab_canvas
    AtelierTab.FILES -> R.string.atelier_tab_files
}

private fun AtelierTab.icon(): ImageVector = when (this) {
    AtelierTab.LAYERS -> Icons.Default.Layers
    AtelierTab.TOOLS -> Icons.Default.Build
    AtelierTab.CANVAS -> Icons.Default.GridOn
    AtelierTab.FILES -> Icons.Default.FolderOpen
}

@Composable
private fun AtelierTabButton(
    label: String,
    icon: ImageVector,
    selected: Boolean,
    modifier: Modifier = Modifier,
    onClick: () -> Unit,
) {
    val shape = RoundedCornerShape(10.dp)
    val tint = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight
    Column(
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.Center,
        modifier = modifier
            .heightIn(min = 48.dp)
            .clip(shape)
            .background(if (selected) EsquisseColors.StudioSelectedBg else EsquisseColors.StudioFloatingElevated)
            .border(if (selected) 1.dp else 0.dp, if (selected) EsquisseColors.StudioAccent else Color.Transparent, shape)
            .selectable(selected, role = Role.Tab, onClick = onClick)
            .padding(horizontal = 4.dp, vertical = 4.dp),
    ) {
        Icon(icon, contentDescription = null, tint = tint, modifier = Modifier.size(18.dp))
        Text(
            text = label,
            color = tint,
            fontSize = 12.sp,
            fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Calques
// ---------------------------------------------------------------------------------------------------------------

/** Hauteur minimale d'une ligne (deux rangées de contrôles) ; elle grandit avec la taille des caractères. */
private val ROW_MIN_HEIGHT = 100.dp
private val ROW_GAP = 10.dp

/** Taille tactile minimale des contrôles directs d'une ligne ; le visuel de la pilule et de la puce reste plus fin. */
private val LAYER_TOUCH_TARGET = 48.dp
private val LAYER_CHIP_HEIGHT = 34.dp

@Composable
private fun LayersTab(
    controller: AtelierController,
    capabilities: AtelierCapabilities?,
    onEditVector: (Int) -> Unit = {},
    onSelectLayerPixels: (Int) -> Unit = {},
) {
    val nodes = controller.nodes
    val fullDisplay = controller.layers.asReversed()
    var filterId by rememberSaveable { mutableStateOf<String?>(null) }
    val folder = controller.layerFolders.firstOrNull { it.id == filterId }
    val folderMembers = if (folder == null) emptyList() else fullDisplay.filter { it.id in folder.layerIds }
    var editingFolder by remember { mutableStateOf(false) }
    var expandedId by rememberSaveable { mutableIntStateOf(-1) }
    var toDelete by remember { mutableStateOf<EngineLayer?>(null) }
    var confirm by remember { mutableStateOf<GroupConfirm?>(null) }
    var dragId by remember { mutableIntStateOf(-1) }
    var dragDy by remember { mutableFloatStateOf(0f) }
    val density = LocalDensity.current
    // Hauteur réelle des lignes : le pas du glissement suit la taille des caractères.
    var rowHeightPx by remember { mutableIntStateOf(0) }
    val stepPx = with(density) { maxOf(ROW_MIN_HEIGHT.toPx(), rowHeightPx.toFloat()) + ROW_GAP.toPx() }
    // Un dossier filtre les calques à plat ; sinon l'arbre, sans les enfants du groupe en cours de glissement.
    val rows = remember(nodes, folder, dragId) {
        if (folder == null) {
            LayerListModel.visibleRows(nodes, hiddenChildrenOf = dragId)
        } else {
            LayerListModel.visibleRows(nodes, expandAll = true)
                .filter { !it.node.isGroup && it.node.id in folder.layerIds }
        }
    }
    val currentRows by rememberUpdatedState(rows)
    val currentNodes by rememberUpdatedState(nodes)
    // derivedStateOf : la position du doigt ne recompose le panneau que lorsque la cible change.
    val drop by remember(stepPx) {
        derivedStateOf {
            val from = currentRows.indexOfFirst { it.node.id == dragId }
            if (from < 0) {
                null
            } else {
                LayerListModel.dropTarget(currentNodes, currentRows, from, dragDy / stepPx, controller.maxGroupDepth)
            }
        }
    }

    val advisedLayers = capabilities?.advisedLayerCount ?: AtelierCapabilities.ADVISED_LAYERS_MODEST
    val newVectorCd = stringResource(R.string.ux_vector_new_layer_cd)
    LayerExtraActions(controller)

    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
        // En grands caractères, l'onglet sélectionné suffit à titrer.
        if (largeText()) Spacer(Modifier.weight(1f)) else SectionTitle(stringResource(R.string.atelier_tab_layers), Modifier.weight(1f))
        if (folder == null) {
            AtelierChip(stringResource(R.string.ux_groupes_new), false, onClick = controller::addGroup)
        }
        AtelierChip(
            label = stringResource(R.string.ux_vector_new_layer),
            selected = false,
            modifier = Modifier.semantics { contentDescription = newVectorCd },
            onClick = { controller.addVectorLayer(folder?.id) },
        )
        IconButton(onClick = { controller.addLayer(folder?.id) }, modifier = Modifier.size(48.dp)) {
            Icon(Icons.Default.Add, stringResource(R.string.layer_add), tint = EsquisseColors.StudioAccent)
        }
    }
    if (controller.layers.size > advisedLayers) {
        Text(
            stringResource(R.string.layer_recommended_warning, advisedLayers),
            color = EsquisseColors.StudioAccent,
            fontSize = 12.sp,
            modifier = Modifier.padding(bottom = 4.dp),
        )
    }
    Row(
        horizontalArrangement = Arrangement.spacedBy(4.dp),
        modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
    ) {
        if (controller.layerFolders.isNotEmpty()) {
            AtelierChoiceChip(stringResource(R.string.layer_folders_all), folder == null) { filterId = null }
            controller.layerFolders.forEach { entry ->
                AtelierChoiceChip(entry.name, entry.id == folder?.id) { filterId = entry.id }
            }
        }
        AtelierChip(stringResource(R.string.layer_folder_new), false) {
            filterId = null
            editingFolder = true
        }
        if (folder != null) {
            AtelierChip(stringResource(R.string.layer_folder_edit), false) { editingFolder = true }
        }
    }
    if (editingFolder) {
        LayerFolderDialog(
            folder = folder,
            onDismiss = { editingFolder = false },
            onSave = { name ->
                if (folder == null) {
                    filterId = controller.createLayerFolder(name)
                    if (filterId != null && controller.activeLayerId > 0) {
                        controller.moveLayerToFolder(controller.activeLayerId, filterId)
                    }
                } else {
                    controller.renameLayerFolder(folder.id, name)
                }
                editingFolder = false
            },
            onRemove = {
                folder?.let { controller.removeLayerFolder(it.id) }
                filterId = null
                editingFolder = false
            },
        )
    }
    if (folder != null) {
        TextButton(onClick = { controller.toggleLayerFolderVisibility(folder.id) }) {
            Text(stringResource(if (folder.hidden) R.string.layer_folder_show else R.string.layer_folder_hide))
        }
    }
    if (folder != null && folderMembers.size >= 2) {
        val contiguous = LayerListModel.adjacentSiblings(nodes, folderMembers.map { it.id }.toSet())
        val clipInsideFolder = !folderMembers.last().clip || folderMembers.last() == fullDisplay.last()
        var configureComposite by rememberSaveable(folder.id) { mutableStateOf(false) }
        TextButton(
            enabled = contiguous && clipInsideFolder,
            onClick = { configureComposite = true },
        ) { Text(stringResource(R.string.layer_folder_composite)) }
        if (configureComposite && contiguous && clipInsideFolder) {
            LayerCompositeDialog(
                onDismiss = { configureComposite = false },
                onCreate = { opacity, blendMode ->
                    controller.copyFolderComposite(folder, opacity, blendMode)
                    configureComposite = false
                    filterId = null
                },
            )
        }
        if (!contiguous || !clipInsideFolder) {
            Text(
                stringResource(R.string.layer_folder_composite_sequence),
                color = EsquisseColors.StudioMutedLight,
                fontSize = 12.sp,
            )
        }
    }
    if (folder != null && folderMembers.isEmpty()) {
        Text(stringResource(R.string.layer_folder_empty), color = EsquisseColors.StudioMutedLight, fontSize = 12.sp)
    }
    val inSheet = LocalPanelInSheet.current
    if (!inSheet) LayerRowsHint()
    var openSwipeId by remember { mutableIntStateOf(-1) }
    var openSwipeSide by remember { mutableStateOf<SwipeSide?>(null) }
    val hasGroups = nodes.any { it.isGroup }
    rows.forEachIndexed { index, row ->
        val node = row.node
        key(node.id) {
            val dragging = dragId == node.id
            val rowFocus = remember { FocusRequester() }
            val nesting = if (folder == null) row.nesting else 0
            val indent = LayerListModel.indentDp(nesting).dp
            val rank = controller.layers.indexOfFirst { it.id == node.id } + 1
            val description = if (hasGroups) rowDescription(row, rank) else null
            val hint = drop?.takeIf { it.rowId == node.id }
            // Sans dossier : parmi les frères. Dans un dossier : à la place du voisin affiché.
            val stepSpot = { up: Boolean ->
                if (folder == null) {
                    LayerListModel.stepSpot(nodes, node.id, up)
                } else {
                    rows.getOrNull(if (up) index - 1 else index + 1)
                        ?.let { LayerListModel.besideSpot(nodes, node.id, it.node.id, above = up) }
                }
            }
            val onMoveUp: (() -> Unit)? = stepSpot(true)?.let { spot -> { controller.moveNode(node.id, spot) } }
            val onMoveDown: (() -> Unit)? = stepSpot(false)?.let { spot -> { controller.moveNode(node.id, spot) } }
            val onSwipeOpenChange: (SwipeSide?) -> Unit = { side ->
                if (side != null) {
                    openSwipeId = node.id
                    openSwipeSide = side
                } else if (openSwipeId == node.id) {
                    openSwipeId = -1
                    openSwipeSide = null
                }
            }
            val onDragStart = { dragId = node.id; dragDy = 0f; controller.onDragFeedback(true) }
            val onDragEnd = {
                val target = drop
                dragId = -1
                dragDy = 0f
                controller.onDragFeedback(false)
                if (target != null) controller.moveNode(node.id, target.spot)
            }
            val moves = nodeMoves(controller, node, onMoveUp, onMoveDown, inTree = folder == null)
            val detailsUp: (() -> Unit)? = onMoveUp?.let { move -> { rowFocus.requestFocus(); move() } }
            val detailsDown: (() -> Unit)? = onMoveDown?.let { move -> { rowFocus.requestFocus(); move() } }
            Column(
                modifier = Modifier
                    .zIndex(if (dragging) 1f else 0f)
                    .offset { IntOffset(0, if (dragging) dragDy.roundToInt() else 0) }
                    // Cible refusée (profondeur dépassée) : grisée.
                    .alpha(if (hint?.valid == false) 0.4f else 1f),
            ) {
                if (node.isGroup) {
                    GroupRow(
                        group = node,
                        indent = indent,
                        nesting = nesting,
                        description = description.orEmpty(),
                        hiddenByGroup = row.hiddenByAncestor,
                        containsActive = LayerListModel.hidesActive(nodes, node, controller.activeLayerId),
                        hasMask = node.hasMask,
                        maskEnabled = node.maskEnabled,
                        maskThumb = controller.maskThumbs[node.id],
                        maskEditing = controller.maskEditNodeId == node.id,
                        onEditMask = { controller.editMask(node.id) },
                        dropInto = hint?.into == true && hint.valid,
                        locked = controller.isLocked(node.id),
                        dragging = dragging,
                        rowFocus = rowFocus,
                        moves = moves,
                        onHeight = { rowHeightPx = it },
                        swipeOpen = if (openSwipeId == node.id) openSwipeSide else null,
                        onSwipeOpenChange = onSwipeOpenChange,
                        onSwipeThreshold = { controller.onSwipeThreshold() },
                        onToggleExpanded = { controller.setGroupExpanded(node.id, !node.expanded) },
                        onToggleVisible = { controller.updateGroup(node.copy(visible = !node.visible)) },
                        onBlendMode = { controller.updateGroup(node.copy(blendMode = it)) },
                        opacityActions = opacityActions(controller, node.id),
                        onDelete = { confirm = GroupConfirm(GroupAction.DELETE, node) },
                        onMore = { expandedId = if (expandedId == node.id) -1 else node.id },
                        onDragStart = onDragStart,
                        onDrag = { dragDy += it },
                        onDragEnd = onDragEnd,
                    )
                } else {
                    val layer = node.toLayer()
                    LayerRow(
                        linkLabel = controller.sheetLinks[layer.id]?.let { sheetLinkLabel(it) },
                        layer = layer,
                        // Sans nom donné, le rang affiché aussi par la palette flottante.
                        displayName = layer.name.ifBlank {
                            stringResource(R.string.layer_default_name, controller.layers.indexOfFirst { it.id == layer.id } + 1)
                        },
                        indent = indent,
                        nesting = nesting,
                        description = description,
                        hiddenByGroup = row.hiddenByAncestor,
                        rowFocus = rowFocus,
                        moves = moves,
                        onHeight = { rowHeightPx = it },
                        active = layer.id == controller.activeLayerId,
                        thumb = controller.thumbs[layer.id],
                        hasMask = node.hasMask,
                        maskEnabled = node.maskEnabled,
                        maskThumb = controller.maskThumbs[node.id],
                        maskEditing = controller.maskEditNodeId == node.id,
                        onEditMask = { controller.editMask(node.id) },
                        dragging = dragging,
                        locked = controller.isLocked(layer.id),
                        swipeOpen = if (openSwipeId == layer.id) openSwipeSide else null,
                        onSwipeOpenChange = onSwipeOpenChange,
                        canDelete = fullDisplay.size > 1,
                        onToggleLock = { controller.toggleLayerLock(layer.id) },
                        onDuplicate = { controller.duplicateLayer(layer.id) },
                        onDelete = { toDelete = layer },
                        onDeleteNow = { controller.removeLayer(layer.id) },
                        hiddenInTimelapse = layer.id in controller.timelapseHiddenLayers,
                        onToggleTimelapse = { controller.toggleTimelapseHidden(layer.id) },
                        onSwipeThreshold = { controller.onSwipeThreshold() },
                        onSelect = { controller.selectLayer(layer.id) },
                        onToggleVisible = { controller.updateLayer(layer.copy(visible = !layer.visible)) },
                        onBlendMode = { controller.updateLayer(layer.copy(blendMode = it)) },
                        eyeState = LayerRowMath.eyeState(layer.id, layer.visible, controller.layerFolders),
                        opacityActions = opacityActions(controller, layer.id),
                        onMore = { expandedId = if (expandedId == layer.id) -1 else layer.id },
                        onDragStart = onDragStart,
                        onDrag = { dragDy += it },
                        onDragEnd = onDragEnd,
                    )
                }
                if (expandedId == node.id && !dragging) {
                    if (node.isGroup) {
                        GroupDetails(
                            controller = controller,
                            group = node,
                            onMoveUp = detailsUp,
                            onMoveDown = detailsDown,
                            onConfirm = { confirm = GroupConfirm(it, node) },
                        )
                    } else {
                        val layer = node.toLayer()
                        LayerDetails(
                            layer = layer,
                            onMoveUp = detailsUp,
                            onMoveDown = detailsDown,
                            canDelete = fullDisplay.size > 1,
                            canMergeDown = LayerListModel.canMergeDown(nodes, layer.id),
                            mergeBakesMasks = LayerListModel.mergeDownBakesMasks(nodes, layer.id),
                            clipBlocked = LayerListModel.clipBlockedByPassThrough(nodes, layer.id),
                            treeActions = { NodeTreeActions(controller, node) },
                            maskActions = { MaskActions(controller, node) },
                            folders = controller.layerFolders,
                            onFolderChange = { controller.moveLayerToFolder(layer.id, it) },
                            opacityActions = opacityActions(controller, layer.id),
                            onChange = { controller.updateLayer(it) },
                            relief = node.relief.takeUnless { node.isVector },
                            onToggleRelief = { controller.setLayerRelief(layer.id, !node.relief) },
                            onRename = { controller.renameLayer(layer.id, it) },
                            onDuplicate = { controller.duplicateLayer(layer.id) },
                            onMergeDown = { controller.mergeLayerDown(layer.id) },
                            onClear = { controller.clearLayer(layer.id) },
                            onFlipH = { controller.flipLayer(layer.id, true) },
                            onFlipV = { controller.flipLayer(layer.id, false) },
                            isReference = controller.referenceLayerId == layer.id,
                            onToggleReference = { controller.toggleReferenceLayer(layer.id) },
                            locked = controller.isLocked(layer.id),
                            onToggleLock = { controller.toggleLayerLock(layer.id) },
                            hiddenInTimelapse = layer.id in controller.timelapseHiddenLayers,
                            onToggleTimelapse = { controller.toggleTimelapseHidden(layer.id) },
                            studioActions = {
                                SheetLinkDetails(controller, layer.id)
                                StudioLayerActions(controller, layer.id)
                            },
                            onEditVector = if (layer.isVector) ({ onEditVector(layer.id) }) else null,
                            onRasterizeVector = if (layer.isVector) ({ controller.rasterizeVectorLayer(layer.id) }) else null,
                            onSelectPixels = { onSelectLayerPixels(layer.id) },
                            onDelete = { toDelete = layer },
                        )
                    }
                }
            }
        }
    }
    // Peu de hauteur dans la feuille basse : les calques d'abord.
    if (inSheet) LayerRowsHint()
    toDelete?.let { l ->
        AlertDialog(
            onDismissRequest = { toDelete = null },
            title = { Text(stringResource(R.string.layer_delete)) },
            text = { Text(stringResource(R.string.layer_delete_confirm, l.name)) },
            confirmButton = {
                TextButton(onClick = { controller.removeLayer(l.id); toDelete = null; expandedId = -1 }) {
                    Text(stringResource(R.string.action_delete))
                }
            },
            dismissButton = { TextButton(onClick = { toDelete = null }) { Text(stringResource(R.string.action_cancel)) } },
        )
    }
    confirm?.let { pending ->
        GroupConfirmDialog(
            pending = pending,
            onDismiss = { confirm = null },
            onConfirm = {
                runGroupAction(controller, pending)
                confirm = null
                expandedId = -1
            },
        )
    }
}

@Composable
private fun LayerRowsHint() {
    Text(
        stringResource(R.string.layer_rows_hint),
        color = EsquisseColors.StudioMutedLight,
        fontSize = 12.sp,
    )
}

// ---- Groupes de calques ----

private enum class GroupAction(val label: Int, val message: Int) {
    UNGROUP(R.string.ux_groupes_ungroup, R.string.ux_groupes_ungroup_confirm),
    FLATTEN(R.string.ux_groupes_flatten, R.string.ux_groupes_flatten_confirm),
    DELETE(R.string.ux_groupes_delete, R.string.ux_groupes_delete_confirm),
}

private data class GroupConfirm(val action: GroupAction, val group: EngineNode)

private fun runGroupAction(controller: AtelierController, pending: GroupConfirm) {
    when (pending.action) {
        GroupAction.UNGROUP -> controller.ungroup(pending.group.id)
        GroupAction.FLATTEN -> controller.flattenGroup(pending.group.id)
        GroupAction.DELETE -> controller.removeGroup(pending.group.id)
    }
}

@Composable
private fun GroupConfirmDialog(pending: GroupConfirm, onDismiss: () -> Unit, onConfirm: () -> Unit) {
    val name = nodeName(pending.group)
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(pending.action.label)) },
        text = { Text(stringResource(pending.action.message, name)) },
        confirmButton = { TextButton(onClick = onConfirm) { Text(stringResource(pending.action.label)) } },
        dismissButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.action_cancel)) } },
    )
}

@Composable
private fun nodeName(node: EngineNode): String =
    node.name.ifBlank { stringResource(R.string.ux_groupes_unnamed) }

/** Description TalkBack : nom, groupe parent et niveau. */
@Composable
private fun rowDescription(row: LayerTreeRow, rank: Int): String {
    // Un calque jamais renommé est annoncé par son rang (« Calque 2 »).
    val noName = stringResource(R.string.ux_groupes_no_name)
    val name = row.node.name.ifBlank { if (row.node.isGroup) noName else rank.toString() }
    val parent = row.parentName?.ifBlank { noName }
    val group = row.node.isGroup
    return if (parent == null) {
        val res = if (group) R.string.ux_groupes_row_group else R.string.ux_groupes_row_layer
        stringResource(res, name, row.level)
    } else {
        val res = if (group) R.string.ux_groupes_row_group_in else R.string.ux_groupes_row_layer_in
        stringResource(res, name, parent, row.level)
    }
}

/** Suite d'un réglage d'opacité en direct : aperçu, puis enregistrement, ou retour en arrière. */
private class OpacityActions(val preview: (Float) -> Unit, val commit: (Float) -> Unit, val cancel: () -> Unit)

private fun opacityActions(controller: AtelierController, id: Int) = OpacityActions(
    preview = { controller.previewLayerOpacity(id, it) },
    commit = { controller.setLayerOpacity(id, it) },
    cancel = { controller.cancelLayerOpacityPreview() },
)

/** Déplacements d'une ligne sans glisser : menu de la poignée et actions de lecteur d'écran. */
@Composable
private fun nodeMoves(
    controller: AtelierController,
    node: EngineNode,
    onMoveUp: (() -> Unit)?,
    onMoveDown: (() -> Unit)?,
    inTree: Boolean,
): List<HandleAction> {
    val nodes = controller.nodes
    val up = stringResource(R.string.ux_layers_move_up)
    val down = stringResource(R.string.ux_layers_move_down)
    val out = stringResource(R.string.ux_groupes_move_out)
    val targets = if (inTree) LayerListModel.moveIntoTargets(nodes, node.id, controller.maxGroupDepth) else emptyList()
    val intoLabels = targets.map { stringResource(R.string.layer_move_into_named, nodeName(it)) }
    return buildList {
        onMoveUp?.let { add(HandleAction(up, it)) }
        onMoveDown?.let { add(HandleAction(down, it)) }
        if (inTree) {
            LayerListModel.moveOutSpot(nodes, node.id)?.let { spot ->
                add(HandleAction(out) { controller.moveNode(node.id, spot) })
            }
        }
        targets.forEachIndexed { i, target ->
            add(HandleAction(intoLabels[i]) { controller.moveNode(node.id, LayerListModel.topSpot(nodes, target.id, node.id)) })
        }
    }
}

/** Poignée d'une ligne : elle se glisse aussitôt, sans appui long ; un simple toucher ouvre les mêmes déplacements en menu. */
@Composable
private fun RowDragHandle(
    id: Int,
    name: String,
    moves: List<HandleAction>,
    onDragStart: () -> Unit,
    onDrag: (Float) -> Unit,
    onDragEnd: () -> Unit,
) {
    var menuOpen by remember { mutableStateOf(false) }
    val start by rememberUpdatedState(onDragStart)
    val drag by rememberUpdatedState(onDrag)
    val end by rememberUpdatedState(onDragEnd)
    val description = stringResource(R.string.layer_drag_named, name)
    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .size(LAYER_TOUCH_TARGET)
            .pointerInput(id) {
                detectVerticalDragGestures(
                    onDragStart = { start() },
                    onVerticalDrag = { change, amount ->
                        change.consume()
                        drag(amount)
                    },
                    onDragEnd = { end() },
                    onDragCancel = { end() },
                )
            }
            .clickable(enabled = moves.isNotEmpty(), role = Role.Button) { menuOpen = true }
            .semantics { contentDescription = description },
    ) {
        Icon(Icons.Default.DragHandle, contentDescription = null, tint = EsquisseColors.StudioMutedLight)
        DropdownMenu(expanded = menuOpen, onDismissRequest = { menuOpen = false }) {
            moves.forEach { move ->
                DropdownMenuItem(
                    text = { Text(move.label) },
                    onClick = {
                        menuOpen = false
                        move.run()
                    },
                )
            }
        }
    }
}

/** Seconde rangée d'une ligne : mode de fusion et opacité, réglables sans ouvrir les détails. */
@Composable
private fun RowDirectControls(
    blendMode: Int,
    isGroup: Boolean,
    opacity: Float,
    onBlendMode: (Int) -> Unit,
    opacityActions: OpacityActions,
) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
        modifier = Modifier.fillMaxWidth().padding(start = 10.dp, end = 10.dp),
    ) {
        Box(modifier = Modifier.weight(1f)) { LayerBlendMenu(blendMode, isGroup = isGroup, onModeChange = onBlendMode) }
        LayerOpacityPill(opacity, opacityActions, Modifier.weight(1f))
    }
}

@Composable
private fun GroupRow(
    group: EngineNode,
    indent: Dp,
    nesting: Int,
    description: String,
    hiddenByGroup: Boolean,
    containsActive: Boolean,
    hasMask: Boolean,
    maskEnabled: Boolean,
    maskThumb: android.graphics.Bitmap?,
    maskEditing: Boolean,
    onEditMask: () -> Unit,
    dropInto: Boolean,
    locked: Boolean,
    dragging: Boolean,
    rowFocus: FocusRequester,
    moves: List<HandleAction>,
    onHeight: (Int) -> Unit,
    swipeOpen: SwipeSide?,
    onSwipeOpenChange: (SwipeSide?) -> Unit,
    onSwipeThreshold: () -> Unit,
    onToggleExpanded: () -> Unit,
    onToggleVisible: () -> Unit,
    onBlendMode: (Int) -> Unit,
    opacityActions: OpacityActions,
    onDelete: () -> Unit,
    onMore: () -> Unit,
    onDragStart: () -> Unit,
    onDrag: (Float) -> Unit,
    onDragEnd: () -> Unit,
) {
    val name = nodeName(group)
    val spokenName = group.name.ifBlank { stringResource(R.string.ux_groupes_no_name) }
    val moveActions = moves.map { move -> CustomAccessibilityAction(move.label) { move.run(); true } }
    val expandedState = stringResource(
        if (group.expanded) R.string.ux_groupes_state_expanded else R.string.ux_groupes_state_collapsed,
    )
    val activeState = stringResource(R.string.ux_groupes_contains_active)
    val state = if (containsActive) "$expandedState, $activeState" else expandedState
    val shape = RoundedCornerShape(12.dp)
    val borderWidth = when {
        dropInto -> 2.dp
        containsActive -> 1.dp
        else -> 0.dp
    }
    val currentOnDragStart by rememberUpdatedState(onDragStart)
    val currentOnDrag by rememberUpdatedState(onDrag)
    val currentOnDragEnd by rememberUpdatedState(onDragEnd)
    val endActions = listOf(
        SwipeRowAction(
            Icons.Default.Delete,
            stringResource(R.string.ux_groupes_delete),
            EsquisseColors.StudioDanger,
            onClick = onDelete,
        ),
    )
    val startActions = listOf(
        SwipeRowAction(
            if (group.visible) Icons.Default.VisibilityOff else Icons.Default.Visibility,
            stringResource(if (group.visible) R.string.layer_hide else R.string.layer_show),
            EsquisseColors.StudioPaperDefault,
            onClick = onToggleVisible,
        ),
    )
    // Les actions du balayage existent aussi pour le lecteur d'écran.
    val rowActions = moveActions + (startActions + endActions).filter { it.enabled }.map { action ->
        CustomAccessibilityAction(action.label) { action.onClick(); true }
    }
    SwipeRevealRow(
        open = swipeOpen,
        onOpenChange = onSwipeOpenChange,
        minHeight = ROW_MIN_HEIGHT,
        modifier = Modifier.padding(start = indent),
        endActions = endActions,
        startActions = startActions,
        onThreshold = onSwipeThreshold,
    ) {
        Column(
            verticalArrangement = Arrangement.Center,
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(min = ROW_MIN_HEIGHT)
                .onSizeChanged { onHeight(it.height) }
                .clip(shape)
                .background(if (dragging) Color(0xFF3A3A40) else EsquisseColors.StudioFloatingElevated)
                .border(borderWidth, if (borderWidth > 0.dp) EsquisseColors.StudioAccent else Color.Transparent, shape)
                .pointerInput(group.id) {
                    detectDragGesturesAfterLongPress(
                        onDragStart = { currentOnDragStart() },
                        onDrag = { change, amount ->
                            change.consume()
                            currentOnDrag(amount.y)
                        },
                        onDragEnd = { currentOnDragEnd() },
                        onDragCancel = { currentOnDragEnd() },
                    )
                }
                .focusRequester(rowFocus)
                .semantics {
                    contentDescription = description
                    stateDescription = state
                    customActions = rowActions
                }
                .clickable(role = Role.Button) {
                    if (swipeOpen != null) onSwipeOpenChange(null) else onToggleExpanded()
                },
        ) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                RowDragHandle(group.id, spokenName, moves, onDragStart, onDrag, onDragEnd)
                IconButton(onClick = onToggleExpanded, modifier = Modifier.size(LAYER_TOUCH_TARGET)) {
                    Icon(
                        if (group.expanded) Icons.Default.KeyboardArrowDown else Icons.AutoMirrored.Filled.KeyboardArrowRight,
                        stringResource(
                            if (group.expanded) R.string.ux_groupes_collapse else R.string.ux_groupes_expand,
                            spokenName,
                        ),
                        tint = EsquisseColors.StudioAccent,
                    )
                }
                if (hasMask && (nesting < NARROW_NESTING || maskEditing)) {
                    MaskThumbButton(maskThumb, spokenName, maskEnabled, maskEditing, 32.dp, onEditMask)
                }
                Text(
                    name,
                    color = if (group.visible && !hiddenByGroup) {
                        EsquisseColors.StudioPaperDefault
                    } else {
                        EsquisseColors.StudioMutedLight
                    },
                    fontSize = 13.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f).padding(horizontal = 4.dp),
                )
                if (locked) {
                    Icon(
                        Icons.Default.Lock,
                        stringResource(R.string.layer_locked_badge),
                        tint = EsquisseColors.StudioMutedLight,
                        modifier = Modifier.size(16.dp),
                    )
                }
                LayerEyeButton(
                    name = spokenName,
                    eyeState = if (group.visible) LayerEyeState.VISIBLE else LayerEyeState.HIDDEN,
                    hiddenByGroup = hiddenByGroup,
                    onClick = onToggleVisible,
                )
                IconButton(onClick = onMore, modifier = Modifier.size(48.dp)) {
                    Icon(Icons.Default.MoreVert, stringResource(R.string.ux_groupes_more), tint = EsquisseColors.StudioMutedLight)
                }
            }
            RowDirectControls(group.blendMode, isGroup = true, group.opacity, onBlendMode, opacityActions)
        }
    }
}

/** Œil d'une ligne, grisé quand un dossier ou un groupe parent masque déjà le contenu ; l'état le dit aussi en clair. */
@Composable
private fun LayerEyeButton(name: String, eyeState: LayerEyeState, hiddenByGroup: Boolean, onClick: () -> Unit) {
    val hidden = eyeState == LayerEyeState.HIDDEN
    val dimmed = hiddenByGroup || eyeState == LayerEyeState.VISIBLE_FOLDER_HIDDEN
    val state = stringResource(layerEyeStateRes(eyeState, hiddenByGroup))
    IconButton(onClick = onClick, modifier = Modifier.size(48.dp).semantics { stateDescription = state }) {
        Icon(
            if (hidden) Icons.Default.VisibilityOff else Icons.Default.Visibility,
            stringResource(if (hidden) R.string.layer_show_named else R.string.layer_hide_named, name),
            tint = if (dimmed) EsquisseColors.StudioDimmed else EsquisseColors.StudioPaperDefault,
        )
    }
}

/** État annoncé par l'œil : ce que règle la ligne, puis ce qui la masque malgré tout. */
internal fun layerEyeStateRes(eyeState: LayerEyeState, hiddenByGroup: Boolean): Int = when {
    eyeState == LayerEyeState.HIDDEN && hiddenByGroup -> R.string.layer_state_hidden_twice
    eyeState == LayerEyeState.HIDDEN -> R.string.layer_state_hidden
    hiddenByGroup -> R.string.ux_groupes_visible_group_hidden
    eyeState == LayerEyeState.VISIBLE_FOLDER_HIDDEN -> R.string.layer_visible_folder_hidden
    else -> R.string.layer_visible
}

/** Ranger un calque ou un groupe : nouveau groupe, sortie du groupe, déplacement dans un autre. */
@Composable
private fun NodeTreeActions(controller: AtelierController, node: EngineNode) {
    val nodes = controller.nodes
    val targets = LayerListModel.moveIntoTargets(nodes, node.id, controller.maxGroupDepth)
    var choosing by remember(node.id) { mutableStateOf(false) }
    Row(
        horizontalArrangement = Arrangement.spacedBy(6.dp),
        modifier = Modifier.horizontalScroll(rememberScrollState()),
    ) {
        AtelierChip(stringResource(R.string.ux_groupes_wrap), false) { controller.wrapInGroup(node.id) }
        LayerListModel.moveOutSpot(nodes, node.id)?.let { spot ->
            AtelierChip(stringResource(R.string.ux_groupes_move_out), false) { controller.moveNode(node.id, spot) }
        }
        if (targets.isNotEmpty()) {
            Box {
                AtelierChip(stringResource(R.string.ux_groupes_move_into), false) { choosing = true }
                DropdownMenu(expanded = choosing, onDismissRequest = { choosing = false }) {
                    targets.forEach { target ->
                        DropdownMenuItem(
                            text = { Text(nodeName(target)) },
                            onClick = {
                                choosing = false
                                controller.moveNode(node.id, LayerListModel.topSpot(nodes, target.id, node.id))
                            },
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun GroupDetails(
    controller: AtelierController,
    group: EngineNode,
    onMoveUp: (() -> Unit)?,
    onMoveDown: (() -> Unit)?,
    onConfirm: (GroupAction) -> Unit,
) {
    var opacity by remember(group.id, group.opacity) { mutableFloatStateOf(group.opacity) }
    val opacityLabel = stringResource(R.string.slider_opacity)
    var name by remember(group.id) { mutableStateOf(group.name) }
    val studioTextButton = ButtonDefaults.textButtonColors(
        contentColor = EsquisseColors.StudioAccent,
        disabledContentColor = EsquisseColors.StudioDimmed,
    )
    Column(
        verticalArrangement = Arrangement.spacedBy(6.dp),
        modifier = Modifier.fillMaxWidth().padding(start = 8.dp, top = 6.dp, bottom = 6.dp),
    ) {
        Row {
            TextButton(
                enabled = onMoveUp != null,
                onClick = { onMoveUp?.invoke() },
                colors = studioTextButton,
                modifier = Modifier.heightIn(min = 48.dp),
            ) { Text(stringResource(R.string.ux_layers_move_up)) }
            TextButton(
                enabled = onMoveDown != null,
                onClick = { onMoveDown?.invoke() },
                colors = studioTextButton,
                modifier = Modifier.heightIn(min = 48.dp),
            ) { Text(stringResource(R.string.ux_layers_move_down)) }
        }
        Row(verticalAlignment = Alignment.CenterVertically) {
            TextField(
                value = name,
                onValueChange = { name = it.take(60) },
                singleLine = true,
                label = { Text(stringResource(R.string.layer_rename)) },
                modifier = Modifier.weight(1f),
            )
            TextButton(
                onClick = { controller.renameLayer(group.id, name) },
                colors = studioTextButton,
                modifier = Modifier.heightIn(min = 48.dp),
            ) { Text(stringResource(R.string.action_save)) }
        }
        Text(
            stringResource(R.string.layer_opacity_fmt, (opacity * 100).roundToInt()),
            color = EsquisseColors.StudioPaperDefault,
            fontSize = 12.sp,
        )
        Slider(
            value = opacity,
            onValueChange = {
                opacity = it
                controller.previewLayerOpacity(group.id, it)
            },
            onValueChangeFinished = { controller.setLayerOpacity(group.id, opacity) },
            colors = studioSliderColors(),
            modifier = Modifier.semantics { contentDescription = opacityLabel },
        )
        LayerBlendMenu(group.blendMode, showLabel = true, isGroup = true) {
            controller.updateGroup(group.copy(blendMode = it))
        }
        ToggleChip(
            stringResource(R.string.layer_lock),
            controller.isLocked(group.id),
            Icons.Default.Lock,
            Icons.Default.LockOpen,
        ) { controller.toggleLayerLock(group.id) }
        NodeTreeActions(controller, group)
        MaskActions(controller, group)
        Row(
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier.horizontalScroll(rememberScrollState()),
        ) {
            AtelierChip(stringResource(R.string.ux_groupes_ungroup), false) {
                if (LayerListModel.ungroupLosesSettings(group)) {
                    onConfirm(GroupAction.UNGROUP)
                } else {
                    controller.ungroup(group.id)
                }
            }
            if (controller.nodes.any { it.parentId == group.id }) {
                AtelierChip(stringResource(R.string.ux_groupes_flatten), false) {
                    if (LayerListModel.flattenMayChangeLook(controller.nodes, group)) {
                        onConfirm(GroupAction.FLATTEN)
                    } else {
                        controller.flattenGroup(group.id)
                    }
                }
            }
            AtelierChip(stringResource(R.string.ux_groupes_delete), false) { onConfirm(GroupAction.DELETE) }
        }
    }
}

@Composable
private fun LayerCompositeDialog(onDismiss: () -> Unit, onCreate: (Float, Int) -> Unit) {
    var opacity by rememberSaveable { mutableFloatStateOf(1f) }
    var blendMode by rememberSaveable { mutableIntStateOf(EsquisseConstants.BLEND_NORMAL) }
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.layer_folder_composite)) },
        text = {
            Column {
                Text(stringResource(R.string.layer_folder_composite_hidden))
                Text(stringResource(R.string.layer_opacity_fmt, (opacity * 100).roundToInt()))
                Slider(value = opacity, onValueChange = { opacity = it }, colors = studioSliderColors())
                LayerBlendMenu(blendMode, showLabel = true) { blendMode = it }
            }
        },
        confirmButton = {
            TextButton(onClick = { onCreate(opacity, blendMode) }) { Text(stringResource(R.string.action_create)) }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.action_cancel)) } },
    )
}

@Composable
private fun LayerFolderDialog(
    folder: LayerFolder?,
    onDismiss: () -> Unit,
    onSave: (String) -> Unit,
    onRemove: () -> Unit,
) {
    var name by rememberSaveable(folder?.id) { mutableStateOf(folder?.name.orEmpty()) }
    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(if (folder == null) R.string.layer_folder_new else R.string.layer_folder_edit)) },
        text = {
            Column {
                TextField(
                    value = name,
                    onValueChange = { name = it.take(60) },
                    singleLine = true,
                    label = { Text(stringResource(R.string.layer_folder_name)) },
                )
                if (folder != null) {
                    TextButton(onClick = onRemove) { Text(stringResource(R.string.layer_folder_remove)) }
                }
            }
        },
        confirmButton = {
            TextButton(onClick = { onSave(name) }, enabled = name.isNotBlank()) { Text(stringResource(R.string.action_save)) }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.action_cancel)) } },
    )
}

@Composable
private fun LayerRow(
    layer: EngineLayer,
    displayName: String,
    indent: Dp,
    nesting: Int,
    description: String?,
    hiddenByGroup: Boolean,
    rowFocus: FocusRequester,
    moves: List<HandleAction>,
    onHeight: (Int) -> Unit,
    active: Boolean,
    thumb: android.graphics.Bitmap?,
    hasMask: Boolean,
    maskEnabled: Boolean,
    maskThumb: android.graphics.Bitmap?,
    maskEditing: Boolean,
    onEditMask: () -> Unit,
    dragging: Boolean,
    locked: Boolean,
    swipeOpen: SwipeSide?,
    onSwipeOpenChange: (SwipeSide?) -> Unit,
    canDelete: Boolean,
    onToggleLock: () -> Unit,
    onDuplicate: () -> Unit,
    onDelete: () -> Unit,
    onDeleteNow: () -> Unit,
    hiddenInTimelapse: Boolean,
    onToggleTimelapse: () -> Unit,
    onSwipeThreshold: () -> Unit,
    onSelect: () -> Unit,
    onToggleVisible: () -> Unit,
    onBlendMode: (Int) -> Unit,
    eyeState: LayerEyeState,
    opacityActions: OpacityActions,
    onMore: () -> Unit,
    onDragStart: () -> Unit,
    onDrag: (Float) -> Unit,
    onDragEnd: () -> Unit,
    linkLabel: String? = null,
) {
    val moveActions = moves.map { move -> CustomAccessibilityAction(move.label) { move.run(); true } }
    val shape = RoundedCornerShape(12.dp)
    val currentOnDragStart by rememberUpdatedState(onDragStart)
    val currentOnDrag by rememberUpdatedState(onDrag)
    val currentOnDragEnd by rememberUpdatedState(onDragEnd)
    val danger = EsquisseColors.StudioDanger
    val deleteAction = SwipeRowAction(Icons.Default.Delete, stringResource(R.string.layer_delete), danger, canDelete, onDelete)
    // Glisser vers la gauche : Verrouiller, Dupliquer, Supprimer (glissement complet = supprimer, annulable) ;
    // vers la droite : Visible et Timelapse (retour d'essai : « swapper les calques »).
    val endActions = listOfNotNull(
        SwipeRowAction(
            if (locked) Icons.Default.LockOpen else Icons.Default.Lock,
            stringResource(if (locked) R.string.layer_unlock else R.string.layer_lock),
            EsquisseColors.StudioAccent,
            onClick = onToggleLock,
        ),
        SwipeRowAction(Icons.Default.ContentCopy, stringResource(R.string.layer_duplicate), EsquisseColors.StudioPaperDefault, onClick = onDuplicate),
        deleteAction,
    )
    val startActions = listOf(
        SwipeRowAction(
            if (layer.visible) Icons.Default.VisibilityOff else Icons.Default.Visibility,
            stringResource(if (layer.visible) R.string.layer_hide else R.string.layer_show),
            EsquisseColors.StudioPaperDefault,
            onClick = onToggleVisible,
        ),
        SwipeRowAction(
            Icons.Default.Movie,
            stringResource(R.string.layer_timelapse_hide),
            if (hiddenInTimelapse) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight,
            onClick = onToggleTimelapse,
        ),
    )
    // Les actions du balayage existent aussi pour le lecteur d'écran.
    val rowActions = moveActions + (startActions + endActions).filter { it.enabled }.map { action ->
        CustomAccessibilityAction(action.label) { action.onClick(); true }
    }
    SwipeRevealRow(
        open = swipeOpen,
        onOpenChange = onSwipeOpenChange,
        minHeight = ROW_MIN_HEIGHT,
        modifier = Modifier.padding(start = indent),
        endActions = endActions,
        startActions = startActions,
        fullSwipeEnd = if (canDelete) SwipeRowAction(Icons.Default.Delete, stringResource(R.string.layer_delete), danger, onClick = onDeleteNow) else null,
        onThreshold = onSwipeThreshold,
    ) {
        Column(
            verticalArrangement = Arrangement.Center,
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(min = ROW_MIN_HEIGHT)
                .onSizeChanged { onHeight(it.height) }
                .clip(shape)
                .background(if (dragging) Color(0xFF3A3A40) else EsquisseColors.StudioFloatingElevated)
                .border(if (active) 1.5.dp else 0.dp, if (active) EsquisseColors.StudioAccent else Color.Transparent, shape)
                // Appui long n'importe où sur la ligne, puis glisser : déplacer le calque (« rester appuyé sur la puce »).
                .pointerInput(layer.id) {
                    detectDragGesturesAfterLongPress(
                        onDragStart = { currentOnDragStart() },
                        onDrag = { change, amount ->
                            change.consume()
                            currentOnDrag(amount.y)
                        },
                        onDragEnd = { currentOnDragEnd() },
                        onDragCancel = { currentOnDragEnd() },
                    )
                }
                .focusRequester(rowFocus)
                .semantics {
                    selected = active && !maskEditing
                    customActions = rowActions
                    if (description != null) contentDescription = description
                }
                .clickable(role = Role.Button) { if (swipeOpen != null) onSwipeOpenChange(null) else onSelect() },
        ) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                RowDragHandle(layer.id, displayName, moves, onDragStart, onDrag, onDragEnd)
                val thumbSize = if (nesting < NARROW_NESTING) 40.dp else 32.dp
                // Avec un masque, un contour marque la vignette modifiée (pixels ou masque) ; le toucher de la ligne
                // choisit les pixels, celui de la vignette de masque choisit le masque.
                val pixelsOutlined = hasMask && active && !maskEditing
                Box(
                    modifier = Modifier
                        .size(thumbSize)
                        .clip(RoundedCornerShape(6.dp))
                        .background(EsquisseColors.StudioPaperDefault)
                        .border(
                            if (pixelsOutlined) 2.dp else 0.dp,
                            if (pixelsOutlined) EsquisseColors.StudioAccent else Color.Transparent,
                            RoundedCornerShape(6.dp),
                        ),
                ) {
                    if (thumb != null) {
                        Image(thumb.asImageBitmap(), null, contentScale = ContentScale.Fit, modifier = Modifier.size(thumbSize))
                    }
                }
                if (hasMask && (nesting < NARROW_NESTING || maskEditing)) {
                    MaskThumbButton(maskThumb, displayName, maskEnabled, maskEditing, 32.dp, onEditMask)
                }
                if (layer.isVector) {
                    val badgeCd = stringResource(R.string.ux_vector_badge_cd)
                    Box(
                        modifier = Modifier
                            .padding(start = 4.dp)
                            .border(1.dp, EsquisseColors.StudioAccent, RoundedCornerShape(6.dp))
                            .padding(horizontal = 5.dp, vertical = 2.dp)
                            .semantics { contentDescription = badgeCd },
                    ) {
                        Text(
                            stringResource(R.string.ux_vector_badge),
                            color = EsquisseColors.StudioAccent,
                            fontSize = 10.sp,
                            fontWeight = FontWeight.SemiBold,
                        )
                    }
                }
                if (locked) {
                    Icon(
                        Icons.Default.Lock,
                        stringResource(R.string.layer_locked_badge),
                        tint = EsquisseColors.StudioAccent,
                        modifier = Modifier.padding(start = 4.dp).size(16.dp),
                    )
                }
                Column(Modifier.weight(1f).padding(horizontal = 6.dp)) {
                    Text(
                        displayName,
                        color = if (layer.visible && !hiddenByGroup) {
                            EsquisseColors.StudioPaperDefault
                        } else {
                            EsquisseColors.StudioMutedLight
                        },
                        fontSize = 13.sp,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                    )
                    if (linkLabel != null) SheetLinkLabel(linkLabel)
                }
                LayerEyeButton(displayName, eyeState, hiddenByGroup, onToggleVisible)
                IconButton(onClick = onMore, modifier = Modifier.size(48.dp)) {
                    Icon(Icons.Default.MoreVert, stringResource(R.string.layer_more), tint = EsquisseColors.StudioMutedLight)
                }
            }
            RowDirectControls(layer.blendMode, isGroup = false, layer.opacity, onBlendMode, opacityActions)
        }
    }
}

/** Vignette de masque d'une ligne : zone tactile de 48 dp, contour d'accent quand le masque reçoit les traits. */
@Composable
private fun MaskThumbButton(
    thumb: android.graphics.Bitmap?,
    name: String,
    enabled: Boolean,
    editing: Boolean,
    visualSize: Dp,
    onClick: () -> Unit,
) {
    val description = stringResource(R.string.ux_masques_thumb_mask, name)
    val editingLabel = stringResource(R.string.ux_masques_state_editing)
    val offLabel = stringResource(R.string.ux_masques_state_off)
    val state = listOfNotNull(editingLabel.takeIf { editing }, offLabel.takeIf { !enabled }).joinToString(", ")
    val shape = RoundedCornerShape(6.dp)
    Box(
        modifier = Modifier
            .size(LAYER_TOUCH_TARGET)
            .clickable(role = Role.Button, onClick = onClick)
            .semantics {
                contentDescription = description
                selected = editing
                if (state.isNotEmpty()) stateDescription = state
            },
        contentAlignment = Alignment.Center,
    ) {
        Box(
            modifier = Modifier
                .size(visualSize)
                .alpha(if (enabled) 1f else 0.45f)
                .clip(shape)
                .background(Color(0xFF808080))
                .border(
                    if (editing) 2.dp else 1.dp,
                    if (editing) EsquisseColors.StudioAccent else EsquisseColors.StudioBorder,
                    shape,
                ),
        ) {
            if (thumb != null) {
                Image(thumb.asImageBitmap(), null, contentScale = ContentScale.FillBounds, modifier = Modifier.size(visualSize))
            }
        }
    }
}

/**
 * Masque de fusion d'un calque ou d'un groupe : ajout, cible d'édition (pixels ou masque), activation, inversion,
 * application aux pixels (calques seulement) et suppression.
 */
@Composable
private fun MaskActions(controller: AtelierController, node: EngineNode) {
    val chipRow = Modifier.horizontalScroll(rememberScrollState())
    Column(verticalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
        Text(
            stringResource(R.string.ux_masques_title),
            color = EsquisseColors.StudioPaperDefault,
            fontSize = 12.sp,
            modifier = Modifier.semantics { heading() },
        )
        if (!node.hasMask) {
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = chipRow) {
                AtelierChip(stringResource(R.string.ux_masques_add_reveal), false) {
                    controller.addMask(node.id, EsquisseConstants.MASK_REVEAL_ALL)
                }
                AtelierChip(stringResource(R.string.ux_masques_add_hide), false) {
                    controller.addMask(node.id, EsquisseConstants.MASK_HIDE_ALL)
                }
                AtelierChip(stringResource(R.string.ux_masques_add_selection), false) {
                    controller.addMask(node.id, EsquisseConstants.MASK_FROM_SELECTION)
                }
            }
            return@Column
        }
        val editing = controller.maskEditNodeId == node.id
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = chipRow) {
            AtelierChoiceChip(stringResource(R.string.ux_masques_edit_pixels), !editing) {
                if (node.isGroup) controller.editPixels() else controller.selectLayer(node.id)
            }
            AtelierChoiceChip(stringResource(R.string.ux_masques_edit_mask), editing) { controller.editMask(node.id) }
        }
        if (editing) {
            Text(stringResource(R.string.ux_masques_hint), color = EsquisseColors.StudioMutedLight, fontSize = 12.sp)
        }
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically, modifier = chipRow) {
            ToggleChip(
                stringResource(R.string.ux_masques_enabled),
                node.maskEnabled,
                Icons.Default.Visibility,
                Icons.Default.VisibilityOff,
            ) { controller.setMaskEnabled(node.id, !node.maskEnabled) }
            AtelierChip(stringResource(R.string.ux_masques_invert), false) { controller.invertMask(node.id) }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = chipRow) {
            if (MaskModel.canApply(node)) {
                AtelierChip(stringResource(R.string.ux_masques_apply), false) { controller.removeMask(node.id, apply = true) }
            }
            AtelierChip(stringResource(R.string.layer_remove_mask), false) { controller.removeMask(node.id, apply = false) }
        }
        if (node.isGroup) {
            Text(
                stringResource(R.string.ux_masques_apply_unavailable_group),
                color = EsquisseColors.StudioMutedLight,
                fontSize = 12.sp,
            )
        }
    }
}

/** Au-delà de ce nombre d'ancêtres, les éléments décoratifs d'une ligne se réduisent (jamais les cibles). */
private const val NARROW_NESTING = 3

private val BLEND_LABELS = mapOf(
    EsquisseConstants.BLEND_NORMAL to R.string.blend_normal,
    EsquisseConstants.BLEND_MULTIPLY to R.string.blend_multiply,
    EsquisseConstants.BLEND_OVERLAY to R.string.blend_overlay,
    EsquisseConstants.BLEND_SCREEN to R.string.blend_screen,
    EsquisseConstants.BLEND_DARKEN to R.string.blend_darken,
    EsquisseConstants.BLEND_LIGHTEN to R.string.blend_lighten,
    EsquisseConstants.BLEND_COLOR_DODGE to R.string.blend_color_dodge,
    EsquisseConstants.BLEND_ADD to R.string.blend_add,
    EsquisseConstants.BLEND_SOFT_LIGHT to R.string.blend_soft_light,
    EsquisseConstants.BLEND_HUE to R.string.blend_hue,
    EsquisseConstants.BLEND_COLOR to R.string.blend_color,
    EsquisseConstants.BLEND_COLOR_BURN to R.string.ux_groupes_blend_color_burn,
    EsquisseConstants.BLEND_HARD_LIGHT to R.string.ux_groupes_blend_hard_light,
    EsquisseConstants.BLEND_DIFFERENCE to R.string.ux_groupes_blend_difference,
    EsquisseConstants.BLEND_EXCLUSION to R.string.ux_groupes_blend_exclusion,
    EsquisseConstants.BLEND_SATURATION to R.string.ux_groupes_blend_saturation,
    EsquisseConstants.BLEND_LUMINOSITY to R.string.ux_groupes_blend_luminosity,
    EsquisseConstants.BLEND_PASS_THROUGH to R.string.ux_groupes_blend_pass_through,
)

private fun blendLabel(mode: Int): Int = BLEND_LABELS[mode] ?: R.string.blend_normal

/** En-tête d'une famille dans le menu ; Transmettre et Normal n'en ont pas. */
private fun familyLabel(family: BlendFamily): Int? = when (family) {
    BlendFamily.PASS_THROUGH, BlendFamily.NORMAL -> null
    BlendFamily.DARKEN -> R.string.ux_groupes_family_darken
    BlendFamily.LIGHTEN -> R.string.ux_groupes_family_lighten
    BlendFamily.CONTRAST -> R.string.ux_groupes_family_contrast
    BlendFamily.COMPARISON -> R.string.ux_groupes_family_comparison
    BlendFamily.COLOR -> R.string.ux_groupes_family_color
}

/**
 * Pilule d'opacité : la glisser montre le résultat sur la toile, la relâcher l'enregistre (le moteur n'annule pas
 * les propriétés de calque). Un simple toucher ouvre des valeurs et des pas de 5 % ; le lecteur d'écran la traite comme un curseur.
 */
@Composable
private fun LayerOpacityPill(opacity: Float, actions: OpacityActions, modifier: Modifier = Modifier) {
    var live by remember(opacity) { mutableFloatStateOf(-1f) }
    var widthPx by remember { mutableFloatStateOf(1f) }
    var menuOpen by remember { mutableStateOf(false) }
    val dragging = remember { booleanArrayOf(false) }
    val shown = if (live >= 0f) live else opacity
    val neutral = LayerRowMath.isNeutral(shown)
    val current by rememberUpdatedState(actions)
    val currentOpacity by rememberUpdatedState(opacity)
    val label = stringResource(R.string.slider_opacity)
    val valueText = stringResource(R.string.layer_opacity_pill, LayerRowMath.percent(shown))
    val more = stringResource(R.string.layer_opacity_increase)
    val less = stringResource(R.string.layer_opacity_decrease)
    val shape = RoundedCornerShape(17.dp)
    fun commitIfChanged(value: Float) {
        LayerRowMath.commitValue(currentOpacity, value)?.let { current.commit(it) }
    }
    // Panneau fermé pendant le geste : le calque ne garde pas l'aperçu.
    DisposableEffect(Unit) {
        onDispose { if (dragging[0]) current.cancel() }
    }
    // Zone tactile de 48 dp ; seule la pilule de 34 dp est dessinée.
    Box(
        modifier = modifier
            .heightIn(min = LAYER_TOUCH_TARGET)
            .onSizeChanged { widthPx = it.width.toFloat().coerceAtLeast(1f) }
            .pointerInput(Unit) {
                var start = 0f
                var acc = 0f
                var latest = 0f
                var lastEmit = 0L
                detectHorizontalDragGestures(
                    onDragStart = {
                        dragging[0] = true
                        start = currentOpacity
                        acc = 0f
                        latest = start
                        lastEmit = 0L
                        live = start
                    },
                    onHorizontalDrag = { change, amount ->
                        change.consume()
                        acc += amount
                        latest = LayerRowMath.opacityFromDrag(start, acc, widthPx)
                        // Aperçu limité ; la valeur finale est toujours la dernière calculée.
                        val now = change.uptimeMillis
                        if (LayerRowMath.shouldEmitLive(lastEmit, now, latest)) {
                            lastEmit = now
                            live = latest
                            current.preview(latest)
                        }
                    },
                    onDragEnd = {
                        dragging[0] = false
                        val value = LayerRowMath.commitValue(start, latest)
                        if (value != null) {
                            live = value
                            current.commit(value)
                        } else {
                            live = -1f
                            current.cancel()
                        }
                    },
                    onDragCancel = {
                        dragging[0] = false
                        live = -1f
                        current.cancel()
                    },
                )
            }
            .clip(shape)
            .clickable(role = Role.Button) { menuOpen = true }
            .clearAndSetSemantics {
                contentDescription = label
                stateDescription = valueText
                progressBarRangeInfo = ProgressBarRangeInfo(shown.coerceIn(0f, 1f), 0f..1f, OPACITY_STEPS)
                setProgress { target ->
                    commitIfChanged(target.coerceIn(0f, 1f))
                    true
                }
                customActions = listOf(
                    CustomAccessibilityAction(more) { commitIfChanged(LayerRowMath.stepped(currentOpacity, 1)); true },
                    CustomAccessibilityAction(less) { commitIfChanged(LayerRowMath.stepped(currentOpacity, -1)); true },
                )
            },
        contentAlignment = Alignment.Center,
    ) {
        val fill = if (neutral) Color.White.copy(alpha = 0.06f) else EsquisseColors.StudioAccent.copy(alpha = 0.30f)
        Box(
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(min = LAYER_CHIP_HEIGHT)
                .clip(shape)
                .background(Color.White.copy(alpha = 0.08f))
                .drawBehind { drawRect(fill, size = size.copy(width = size.width * shown.coerceIn(0f, 1f))) },
            contentAlignment = Alignment.Center,
        ) {
            Text(
                valueText,
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 12.sp,
                maxLines = 1,
            )
        }
        DropdownMenu(expanded = menuOpen, onDismissRequest = { menuOpen = false }) {
            // Le menu reste ouvert sur les pas, pour les enchaîner.
            DropdownMenuItem(text = { Text(more) }, onClick = { commitIfChanged(LayerRowMath.stepped(currentOpacity, 1)) })
            DropdownMenuItem(text = { Text(less) }, onClick = { commitIfChanged(LayerRowMath.stepped(currentOpacity, -1)) })
            HorizontalDivider()
            OPACITY_PRESETS.forEach { preset ->
                DropdownMenuItem(
                    text = { Text(stringResource(R.string.layer_opacity_pill, preset)) },
                    onClick = {
                        menuOpen = false
                        commitIfChanged(preset / 100f)
                    },
                )
            }
        }
    }
}

private val OPACITY_PRESETS = listOf(100, 75, 50, 25)

/** Crans annoncés entre 0 et 100 % : pas de 5 %. */
private const val OPACITY_STEPS = 19

@Composable
private fun LayerBlendMenu(
    mode: Int,
    showLabel: Boolean = false,
    isGroup: Boolean = false,
    onModeChange: (Int) -> Unit,
) {
    var open by remember { mutableStateOf(false) }
    val modeLabel = stringResource(blendLabel(mode))
    val description = stringResource(R.string.layer_blend_mode_format, modeLabel)
    Box {
        Box(
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(min = LAYER_TOUCH_TARGET)
                .clip(RoundedCornerShape(17.dp))
                .clickable(role = Role.Button) { open = true }
                .semantics { contentDescription = description },
            contentAlignment = if (showLabel) Alignment.CenterStart else Alignment.Center,
        ) {
            // Zone tactile de 48 dp ; la puce dessinée fait 34 dp.
            Box(
                modifier = if (showLabel) {
                    Modifier
                } else {
                    Modifier
                        .fillMaxWidth()
                        .heightIn(min = LAYER_CHIP_HEIGHT)
                        .clip(RoundedCornerShape(17.dp))
                        .background(EsquisseColors.StudioAccent.copy(alpha = 0.14f))
                        .padding(horizontal = 10.dp)
                },
                contentAlignment = Alignment.Center,
            ) {
                Text(
                    if (showLabel) description else modeLabel,
                    color = EsquisseColors.StudioAccent,
                    fontSize = 12.sp,
                    maxLines = 2,
                    textAlign = if (showLabel) TextAlign.Start else TextAlign.Center,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            BlendModeFamilies.forNode(isGroup).forEachIndexed { index, (family, modes) ->
                if (index > 0) HorizontalDivider()
                familyLabel(family)?.let { header ->
                    Text(
                        stringResource(header),
                        color = EsquisseColors.StudioMutedLight,
                        fontSize = 12.sp,
                        fontWeight = FontWeight.SemiBold,
                        modifier = Modifier.padding(horizontal = 12.dp, vertical = 4.dp).semantics { heading() },
                    )
                }
                modes.forEach { value ->
                    DropdownMenuItem(
                        text = { Text(stringResource(blendLabel(value))) },
                        onClick = {
                            open = false
                            if (value != mode) onModeChange(value)
                        },
                        modifier = Modifier.semantics { selected = value == mode },
                    )
                }
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun LayerDetails(
    layer: EngineLayer,
    onMoveUp: (() -> Unit)?,
    onMoveDown: (() -> Unit)?,
    canDelete: Boolean,
    canMergeDown: Boolean,
    mergeBakesMasks: Boolean,
    clipBlocked: Boolean,
    treeActions: @Composable () -> Unit,
    maskActions: @Composable () -> Unit,
    folders: List<LayerFolder>,
    onFolderChange: (String?) -> Unit,
    opacityActions: OpacityActions,
    onChange: (EngineLayer) -> Unit,
    onRename: (String) -> Unit,
    onDuplicate: () -> Unit,
    onMergeDown: () -> Unit,
    onClear: () -> Unit,
    onFlipH: () -> Unit,
    onFlipV: () -> Unit,
    isReference: Boolean,
    onToggleReference: () -> Unit,
    studioActions: @Composable () -> Unit,
    onEditVector: (() -> Unit)? = null,
    onRasterizeVector: (() -> Unit)? = null,
    onSelectPixels: (() -> Unit)? = null,
    onDelete: () -> Unit,
    locked: Boolean = false,
    onToggleLock: () -> Unit = {},
    hiddenInTimelapse: Boolean = false,
    onToggleTimelapse: () -> Unit = {},
    relief: Boolean? = null,
    onToggleRelief: () -> Unit = {},
) {
    var opacity by remember(layer.id, layer.opacity) { mutableFloatStateOf(layer.opacity) }
    val opacityLabel = stringResource(R.string.slider_opacity)
    var name by remember(layer.id) { mutableStateOf(layer.name) }
    Column(
        verticalArrangement = Arrangement.spacedBy(6.dp),
        modifier = Modifier.fillMaxWidth().padding(start = 8.dp, top = 6.dp, bottom = 6.dp),
    ) {
        val studioTextButton = ButtonDefaults.textButtonColors(
            contentColor = EsquisseColors.StudioAccent,
            disabledContentColor = EsquisseColors.StudioDimmed,
        )
        Row {
            TextButton(
                enabled = onMoveUp != null,
                onClick = { onMoveUp?.invoke() },
                colors = studioTextButton,
                modifier = Modifier.heightIn(min = 48.dp),
            ) { Text(stringResource(R.string.ux_layers_move_up)) }
            TextButton(
                enabled = onMoveDown != null,
                onClick = { onMoveDown?.invoke() },
                colors = studioTextButton,
                modifier = Modifier.heightIn(min = 48.dp),
            ) { Text(stringResource(R.string.ux_layers_move_down)) }
        }
        Row(verticalAlignment = Alignment.CenterVertically) {
            TextField(
                value = name,
                onValueChange = { name = it.take(60) },
                singleLine = true,
                label = { Text(stringResource(R.string.layer_rename)) },
                modifier = Modifier.weight(1f),
            )
            TextButton(onClick = { onRename(name) }, colors = studioTextButton, modifier = Modifier.heightIn(min = 48.dp)) {
                Text(stringResource(R.string.action_save))
            }
        }
        maskActions()
        if (folders.isNotEmpty()) {
            var chooseFolder by remember { mutableStateOf(false) }
            val assigned = folders.firstOrNull { layer.id in it.layerIds }
            Box {
                AtelierChip(
                    stringResource(R.string.layer_folder_assignment, assigned?.name ?: stringResource(R.string.layer_folder_none)),
                    false,
                    onClick = { chooseFolder = true },
                )
                DropdownMenu(expanded = chooseFolder, onDismissRequest = { chooseFolder = false }) {
                    DropdownMenuItem(
                        text = { Text(stringResource(R.string.layer_folder_none)) },
                        onClick = { chooseFolder = false; onFolderChange(null) },
                    )
                    folders.forEach { folder ->
                        DropdownMenuItem(
                            text = { Text(folder.name) },
                            onClick = { chooseFolder = false; onFolderChange(folder.id) },
                        )
                    }
                }
            }
        }
        Text(
            stringResource(R.string.layer_opacity_fmt, (opacity * 100).roundToInt()),
            color = EsquisseColors.StudioPaperDefault,
            fontSize = 12.sp,
        )
        Slider(
            value = opacity,
            onValueChange = {
                opacity = it
                opacityActions.preview(it)
            },
            onValueChangeFinished = { opacityActions.commit(opacity) },
            colors = studioSliderColors(),
            modifier = Modifier.semantics { contentDescription = opacityLabel },
        )
        LayerBlendMenu(layer.blendMode, showLabel = true) { onChange(layer.copy(blendMode = it)) }
        treeActions()
        FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            ToggleChip(stringResource(R.string.layer_lock), locked, Icons.Default.Lock, Icons.Default.LockOpen, onClick = onToggleLock)
            ToggleChip(
                stringResource(R.string.layer_timelapse_hide),
                hiddenInTimelapse,
                Icons.Default.VisibilityOff,
                Icons.Default.Movie,
                onClick = onToggleTimelapse,
            )
            if (relief != null) {
                ToggleChip(
                    stringResource(R.string.layer_relief),
                    relief,
                    Icons.Default.Check,
                    Icons.Default.Add,
                    onClick = onToggleRelief,
                )
            }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
            ToggleChip(stringResource(R.string.layer_alpha_lock), layer.alphaLock, Icons.Default.Lock, Icons.Default.LockOpen) {
                onChange(layer.copy(alphaLock = !layer.alphaLock))
            }
            ToggleChip(
                stringResource(R.string.layer_clip),
                layer.clip,
                Icons.Default.Lock,
                Icons.Default.LockOpen,
                // Un écrêtage déjà posé reste désactivable.
                enabled = layer.clip || !clipBlocked,
            ) {
                onChange(layer.copy(clip = !layer.clip))
            }
            Spacer(Modifier.weight(1f))
            IconButton(onClick = onDelete, enabled = canDelete, modifier = Modifier.size(48.dp)) {
                Icon(
                    Icons.Default.Delete,
                    stringResource(R.string.layer_delete),
                    tint = if (canDelete) EsquisseColors.StudioDanger else EsquisseColors.StudioBorder,
                )
            }
        }
        if (clipBlocked) {
            Text(
                stringResource(R.string.ux_groupes_clip_pass_through),
                color = EsquisseColors.StudioMutedLight,
                fontSize = 12.sp,
            )
        }
        Row(
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
        ) {
            AtelierChip(stringResource(R.string.layer_duplicate), false, onClick = onDuplicate)
            if (canMergeDown) {
                AtelierChip(stringResource(R.string.layer_merge_down), false, onClick = onMergeDown)
            }
            if (onSelectPixels != null) {
                AtelierChip(stringResource(R.string.selection_from_layer), false, onClick = onSelectPixels)
            }
            AtelierChoiceChip(stringResource(R.string.layer_reference), isReference, onClick = onToggleReference)
        }
        if (mergeBakesMasks) {
            Text(
                stringResource(R.string.ux_masques_merge_applies),
                color = EsquisseColors.StudioMutedLight,
                fontSize = 12.sp,
            )
        }
        FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            AtelierChip(stringResource(R.string.layer_clear), false, onClick = onClear)
            AtelierChip(stringResource(R.string.layer_flip_h), false, onClick = onFlipH)
            AtelierChip(stringResource(R.string.layer_flip_v), false, onClick = onFlipV)
        }
        if (onEditVector != null || onRasterizeVector != null) {
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                if (onEditVector != null) {
                    AtelierChip(stringResource(R.string.ux_vector_edit), false, onClick = onEditVector)
                }
                if (onRasterizeVector != null) {
                    AtelierChip(stringResource(R.string.ux_vector_rasterize), false, onClick = onRasterizeVector)
                }
            }
        }
        studioActions()
    }
}

@Composable
private fun ToggleChip(
    label: String,
    on: Boolean,
    iconOn: ImageVector,
    iconOff: ImageVector,
    enabled: Boolean = true,
    onClick: () -> Unit,
) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(4.dp),
        modifier = Modifier
            .heightIn(min = 48.dp)
            .alpha(if (enabled) 1f else 0.45f)
            .clip(RoundedCornerShape(10.dp))
            .background(if (on) EsquisseColors.StudioSelectedBg else EsquisseColors.StudioFloatingElevated)
            .toggleable(value = on, enabled = enabled, role = Role.Switch) { onClick() }
            .padding(horizontal = 10.dp),
    ) {
        Icon(
            if (on) iconOn else iconOff, null,
            tint = if (on) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight,
            modifier = Modifier.size(16.dp),
        )
        Text(label, color = if (on) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight, fontSize = 12.sp)
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Outils (séance de dessin)
// ---------------------------------------------------------------------------------------------------------------

@Composable
private fun ToolsTab(
    controller: AtelierController,
    fillActive: Boolean,
    fill: FillSettings,
    onFillActive: (Boolean) -> Unit,
    onFill: (FillSettings) -> Unit,
    historyOpen: Boolean,
    actions: AtelierActions,
    selectionActive: Boolean,
    activeColorArgb: Int,
    gradientType: Int?,
    gradientUseSecondColor: Boolean,
    onGradientSecondColorChange: (Boolean) -> Unit,
    onGradientMode: (Int?) -> Unit,
    liquifyActive: Boolean,
    onToggleLiquify: () -> Unit,
    pickerLayerOnly: Boolean,
    onPickerLayerOnlyChange: (Boolean) -> Unit,
) {
    var showFillSettings by rememberSaveable { mutableStateOf(false) }
    var showPatternPanel by rememberSaveable { mutableStateOf(false) }
    val patternState = stringResource(if (showPatternPanel) R.string.section_state_open else R.string.section_state_closed)
    var patternId by rememberSaveable { mutableIntStateOf(0) }
    var patternScale by rememberSaveable { mutableFloatStateOf(1.0f) }
    var patternAngle by rememberSaveable { mutableFloatStateOf(45f) }

    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
        ToolTile(
            label = stringResource(R.string.sel_start),
            icon = Icons.Default.Gesture,
            active = selectionActive,
            modifier = Modifier.weight(1f),
            onClick = actions.onToggleSelection,
        )
        ToolTile(
            label = stringResource(R.string.actions_fill),
            icon = Icons.Default.FormatColorFill,
            active = fillActive,
            modifier = Modifier.weight(1f),
            onClick = { onFillActive(!fillActive) },
        )
    }
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
        ToolTile(
            label = stringResource(R.string.reference_short),
            icon = Icons.Default.Image,
            active = false,
            modifier = Modifier.weight(1f),
            onClick = actions.onOpenReference,
        )
        ToolTile(
            label = stringResource(R.string.history_short),
            icon = Icons.Default.History,
            active = historyOpen,
            modifier = Modifier.weight(1f),
            onClick = actions.onToggleHistory,
        )
    }
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
        ToolTile(
            label = stringResource(R.string.anim_short),
            icon = Icons.Default.Movie,
            active = false,
            modifier = Modifier.weight(1f),
            onClick = actions.onToggleAnimation,
        )
        ToolTile(
            label = stringResource(R.string.tool_text),
            icon = Icons.Default.TextFields,
            active = false,
            modifier = Modifier.weight(1f),
            onClick = actions.onOpenTextTool,
        )
    }
    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.gradient_title))
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
        AtelierChoiceChip(stringResource(R.string.gradient_linear), gradientType == 0, modifier = Modifier.weight(1f)) {
            onGradientMode(if (gradientType == 0) null else 0)
        }
        AtelierChoiceChip(stringResource(R.string.gradient_radial), gradientType == 1, modifier = Modifier.weight(1f)) {
            onGradientMode(if (gradientType == 1) null else 1)
        }
    }
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
        AtelierChoiceChip(stringResource(R.string.gradient_to_transparent), !gradientUseSecondColor, modifier = Modifier.weight(1f)) {
            onGradientSecondColorChange(false)
        }
        AtelierChoiceChip(stringResource(R.string.gradient_to_secondary), gradientUseSecondColor, modifier = Modifier.weight(1f)) {
            onGradientSecondColorChange(true)
        }
    }
    AtelierChip(stringResource(R.string.liquify_title), liquifyActive, modifier = Modifier.fillMaxWidth()) {
        onToggleLiquify()
    }
    AtelierChip(stringResource(R.string.innov_panel_title), false, modifier = Modifier.fillMaxWidth()) {
        actions.onOpenInnovations()
    }
    CloneToolSection(controller)
    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.picker_source_title))
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
        AtelierChoiceChip(stringResource(R.string.picker_source_canvas), !pickerLayerOnly, modifier = Modifier.weight(1f)) {
            onPickerLayerOnlyChange(false)
        }
        AtelierChoiceChip(stringResource(R.string.picker_source_layer), pickerLayerOnly, modifier = Modifier.weight(1f)) {
            onPickerLayerOnlyChange(true)
        }
    }
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 48.dp)
            .clip(RoundedCornerShape(10.dp))
            .background(EsquisseColors.StudioFloatingElevated)
            .clickable(role = Role.Button) { showPatternPanel = !showPatternPanel }
            .semantics { stateDescription = patternState }
            .padding(horizontal = 12.dp),
    ) {
        Icon(Icons.Default.GridOn, contentDescription = null, tint = EsquisseColors.StudioMutedLight, modifier = Modifier.size(16.dp))
        Text(stringResource(R.string.pattern_title), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp, modifier = Modifier.weight(1f))
        Icon(if (showPatternPanel) Icons.Default.ExpandLess else Icons.Default.ExpandMore, contentDescription = null, tint = EsquisseColors.StudioMutedLight)
    }
    if (showPatternPanel) {
        Column(
            verticalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier
                .fillMaxWidth()
                .clip(RoundedCornerShape(12.dp))
                .background(EsquisseColors.StudioFloatingElevated)
                .padding(10.dp),
        ) {
            val patterns = listOf(
                0 to R.string.pattern_dots,
                1 to R.string.pattern_hatch,
                2 to R.string.pattern_grid,
                3 to R.string.pattern_lines,
            )
            patterns.chunked(2).forEach { row ->
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
                    row.forEach { (id, res) ->
                        AtelierChoiceChip(stringResource(res), patternId == id, modifier = Modifier.weight(1f)) { patternId = id }
                    }
                }
            }
            Text("${"%.1f".format(patternScale)}×", color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
            Slider(value = patternScale, onValueChange = { patternScale = it }, valueRange = 0.5f..4.0f, colors = studioSliderColors())
            Text("${patternAngle.roundToInt()}°", color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
            Slider(value = patternAngle, onValueChange = { patternAngle = it }, valueRange = 0f..180f, colors = studioSliderColors())
            AtelierChip(stringResource(R.string.pattern_apply), true) {
                controller.fillPattern(patternId, patternScale, patternAngle, activeColorArgb)
            }
        }
    }

    AtelierChip(stringResource(R.string.guided_flats), controller.guidedFlatsActive) {
        val enable = !controller.guidedFlatsActive
        controller.setGuidedFlats(enable)
        onFillActive(enable)
    }
    val fillExpanded = fillActive || showFillSettings
    val fillState = stringResource(if (fillExpanded) R.string.section_state_open else R.string.section_state_closed)
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 48.dp)
            .clip(RoundedCornerShape(10.dp))
            .background(EsquisseColors.StudioFloatingElevated)
            .clickable(role = Role.Button) { showFillSettings = !fillExpanded }
            .semantics { stateDescription = fillState }
            .padding(horizontal = 12.dp),
    ) {
        Icon(Icons.Default.Tune, contentDescription = null, tint = EsquisseColors.StudioMutedLight, modifier = Modifier.size(16.dp))
        Text(
            stringResource(R.string.tools_fill_settings),
            color = EsquisseColors.StudioPaperDefault,
            fontSize = 12.sp,
            modifier = Modifier.weight(1f),
        )
        Icon(
            if (fillExpanded) Icons.Default.ExpandLess else Icons.Default.ExpandMore,
            contentDescription = null,
            tint = EsquisseColors.StudioMutedLight,
        )
    }
    if (fillExpanded) {
        Column(
            verticalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier
                .fillMaxWidth()
                .clip(RoundedCornerShape(12.dp))
                .background(EsquisseColors.StudioFloatingElevated)
                .padding(10.dp),
        ) {
            Text(
                stringResource(R.string.fill_tolerance_fmt, (fill.tolerance * 100).roundToInt()),
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 12.sp,
            )
            Slider(
                value = fill.tolerance,
                onValueChange = { onFill(fill.copy(tolerance = it)) },
                colors = studioSliderColors(),
            )
            Text(
                stringResource(R.string.fill_gap_fmt, fill.gapPx),
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 12.sp,
            )
            Slider(
                value = fill.gapPx.toFloat(),
                onValueChange = { onFill(fill.copy(gapPx = it.roundToInt())) },
                valueRange = 0f..12f,
                steps = 11,
                colors = studioSliderColors(),
            )
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                AtelierChoiceChip(
                    stringResource(R.string.fill_reference_layer),
                    !fill.referenceAll,
                    modifier = Modifier.weight(1f),
                ) { onFill(fill.copy(referenceAll = false)) }
                AtelierChoiceChip(
                    stringResource(R.string.fill_reference_all),
                    fill.referenceAll,
                    modifier = Modifier.weight(1f),
                ) { onFill(fill.copy(referenceAll = true)) }
            }
            AtelierChoiceChip(stringResource(R.string.fill_under_line), fill.underLine) {
                onFill(fill.copy(underLine = !fill.underLine))
            }
        }
    }

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.free_sketch_title))
    Text(stringResource(R.string.free_sketch_desc), color = EsquisseColors.StudioMutedLight, fontSize = 12.sp)
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
        listOf(2, 3, 5).forEach { minutes ->
            Box(
                contentAlignment = Alignment.Center,
                modifier = Modifier
                    .weight(1f)
                    .heightIn(min = 48.dp)
                    .clip(RoundedCornerShape(12.dp))
                    .background(EsquisseColors.StudioFloatingElevated)
                    .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(12.dp))
                    .clickable(role = Role.Button) { actions.onStartFreeSketch(minutes) },
            ) {
                Text(stringResource(R.string.free_sketch_minutes_fmt, minutes), color = EsquisseColors.StudioAccent, fontSize = 13.sp)
            }
        }
    }
    WorkspacePrototypeEntry()
}

@Composable
private fun ToolTile(
    label: String,
    icon: ImageVector,
    active: Boolean,
    modifier: Modifier = Modifier,
    onClick: () -> Unit,
) {
    val shape = RoundedCornerShape(12.dp)
    val tint = if (active) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
        modifier = modifier
            .heightIn(min = 52.dp)
            .clip(shape)
            .background(if (active) EsquisseColors.StudioSelectedBg else EsquisseColors.StudioFloatingElevated)
            .border(1.dp, if (active) EsquisseColors.StudioAccent else EsquisseColors.StudioBorder, shape)
            .clickable(role = Role.Button, onClick = onClick)
            .padding(horizontal = 12.dp),
    ) {
        Icon(icon, contentDescription = null, tint = tint, modifier = Modifier.size(20.dp))
        Text(
            text = label,
            color = tint,
            fontSize = 12.sp,
            fontWeight = FontWeight.Medium,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
        )
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Toile (guides, papier, vérification)
// ---------------------------------------------------------------------------------------------------------------

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun CanvasTab(
    controller: AtelierController,
    paperArgb: Int,
    onPaperChange: (Int) -> Unit,
    onResetView: () -> Unit,
    perspective: PerspectiveGuideState,
    onPerspectiveChange: (PerspectiveGuideState) -> Unit,
    onResetPerspective: () -> Unit,
    shapeGuide: ShapeGuideState,
    onShapeGuideChange: (ShapeGuideState) -> Unit,
    stabilizationPct: Float,
    onStabilizationChange: (Float) -> Unit,
    quickShape: Boolean,
    onQuickShapeChange: (Boolean) -> Unit,
) {
    val d = controller.display
    SectionTitle(stringResource(R.string.guides_symmetry))
    val symModes = listOf(
        EsquisseConstants.SYM_NONE to R.string.sym_off,
        EsquisseConstants.SYM_VERTICAL to R.string.sym_vertical,
        EsquisseConstants.SYM_HORIZONTAL to R.string.sym_horizontal,
        EsquisseConstants.SYM_BOTH to R.string.sym_both,
        EsquisseConstants.SYM_RADIAL to R.string.sym_radial,
    )
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        symModes.forEach { (m, res) ->
            AtelierChoiceChip(stringResource(res), d.symmetryMode == m) { controller.applyDisplay(d.copy(symmetryMode = m)) }
        }
    }
    if (d.symmetryMode == EsquisseConstants.SYM_RADIAL) {
        Text(stringResource(R.string.sym_branches_fmt, d.radialCount), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
        Slider(
            value = d.radialCount.toFloat(),
            onValueChange = { controller.applyDisplay(d.withRadialCount(it.roundToInt())) },
            valueRange = DisplayOptions.MIN_RADIAL.toFloat()..DisplayOptions.MAX_RADIAL.toFloat(),
            steps = DisplayOptions.MAX_RADIAL - DisplayOptions.MIN_RADIAL - 1,
            colors = studioSliderColors(),
        )
    }
    if (d.hasSymmetry) {
        Text(
            stringResource(R.string.sym_organic_fmt, (d.organic * 100f).roundToInt()),
            color = EsquisseColors.StudioPaperDefault,
            fontSize = 12.sp,
        )
        val organicLabel = stringResource(R.string.sym_organic)
        Slider(
            value = d.organic,
            onValueChange = { controller.applyDisplay(d.copy(organic = if (it < 0.03f) 0f else it)) },
            colors = studioSliderColors(),
            modifier = Modifier.semantics { contentDescription = organicLabel },
        )
        AtelierChip(stringResource(R.string.sym_center_reset), false) { controller.applyDisplay(d.copy(centerX = null, centerY = null)) }
    }

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.guides_grid))
    val grids = listOf(
        EsquisseConstants.GRID_NONE to R.string.grid_off,
        EsquisseConstants.GRID_DOTS to R.string.grid_dots,
        EsquisseConstants.GRID_SQUARES to R.string.grid_squares,
        EsquisseConstants.GRID_ISO to R.string.grid_iso,
        EsquisseConstants.GRID_THIRDS to R.string.grid_thirds,
    )
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        grids.forEach { (g, res) ->
            AtelierChoiceChip(stringResource(res), d.gridType == g) { controller.applyDisplay(d.copy(gridType = g)) }
        }
    }
    if (d.gridType != EsquisseConstants.GRID_NONE && d.gridType != EsquisseConstants.GRID_THIRDS) {
        Text(stringResource(R.string.grid_spacing_fmt, d.gridSpacing.roundToInt()), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
        Slider(
            value = d.gridSpacing,
            onValueChange = { controller.applyDisplay(d.withGridSpacing(it)) },
            valueRange = DisplayOptions.MIN_GRID_SPACING..DisplayOptions.MAX_GRID_SPACING,
            colors = studioSliderColors(),
        )
    }

    val hasGrid = d.gridType != EsquisseConstants.GRID_NONE
    SwitchRow(stringResource(R.string.grid_snap), d.gridSnap && hasGrid, enabled = hasGrid) { controller.setGridSnap(it) }
    Text(
        stringResource(if (hasGrid) R.string.grid_snap_desc else R.string.grid_snap_needs_grid),
        color = EsquisseColors.StudioMutedLight,
        fontSize = 12.sp,
    )

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.drawing_aids_title))
    DrawingAidControls(stabilizationPct, onStabilizationChange, quickShape, onQuickShapeChange)

    SectionTitle(stringResource(R.string.persp_title))
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
        listOf(0, 1, 2, 3).forEach { count ->
            val label = if (count == 0) stringResource(R.string.persp_off) else pluralStringResource(R.plurals.persp_points, count, count)
            AtelierChoiceChip(label, perspective.vpCount == count, modifier = Modifier.weight(1f)) {
                onPerspectiveChange(perspective.copy(vpCount = count))
            }
        }
    }
    if (perspective.vpCount > 0) {
        SwitchRow(stringResource(R.string.persp_snap), perspective.snap) {
            onPerspectiveChange(perspective.copy(snap = it))
        }
        AtelierChip(stringResource(R.string.persp_reset), false, onClick = onResetPerspective)
    }
    AtelierChip(stringResource(R.string.persp_trace), false, corner = 4.dp) { onPerspectiveChange(perspective.copy(tracing = true)) }

    ShapeGuideSection(shapeGuide, onShapeGuideChange)

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.guides_paper))
    FlowRow(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
        PaperTint.entries.forEachIndexed { i, tint ->
            val tintLabel = stringResource(R.string.paper_tint_named, i + 1, colorHex(tint.argb))
            Box(
                modifier = Modifier
                    .size(48.dp)
                    .padding(4.dp)
                    .clip(CircleShape)
                    .background(Color(tint.argb))
                    .border(
                        if (tint.argb == paperArgb) 2.5.dp else 1.dp,
                        if (tint.argb == paperArgb) EsquisseColors.StudioAccent else EsquisseColors.StudioOutline,
                        CircleShape,
                    )
                    .selectable(tint.argb == paperArgb, role = Role.RadioButton) { onPaperChange(tint.argb) }
                    .semantics { contentDescription = tintLabel },
            )
        }
    }
    // Texture du papier (retour d'essai : « configuration plus profonde du grammage, texture »).
    Text(stringResource(R.string.paper_texture), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.horizontalScroll(rememberScrollState())) {
        PaperTexture.entries.forEach { t ->
            AtelierChoiceChip(stringResource(t.label), controller.paperTexture == t) { controller.selectPaperTexture(t) }
        }
    }
    Text(
        stringResource(R.string.paper_grain_fmt, (controller.paperGrain * 1000f).roundToInt() / 10f),
        color = EsquisseColors.StudioMutedLight,
        fontSize = 12.sp,
    )
    Slider(
        value = controller.paperGrain,
        onValueChange = { controller.setPaperGrain(it, persist = false) },
        onValueChangeFinished = { controller.setPaperGrain(controller.paperGrain, persist = true) },
        valueRange = 0f..PaperTexture.MAX_GRAIN,
        colors = studioSliderColors(),
    )
    TextButton(onClick = controller::resetPaperGrain) {
        Text(stringResource(R.string.paper_reset_grain), color = EsquisseColors.StudioAccent)
    }
    Text(stringResource(R.string.paper_texture_desc), color = EsquisseColors.StudioMutedLight, fontSize = 12.sp)
    Text(stringResource(R.string.paper_vs_brush_grain_hint), color = EsquisseColors.StudioMutedLight, fontSize = 12.sp)

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.guides_check))
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
        CanvasQuickButton(
            label = stringResource(R.string.guides_mirror_short),
            contentDesc = stringResource(R.string.guides_mirror),
            icon = Icons.Default.Flip,
            active = d.mirror,
            modifier = Modifier.weight(1f),
        ) { controller.applyDisplay(d.copy(mirror = !d.mirror)) }
        CanvasQuickButton(
            label = stringResource(R.string.guides_grayscale_short),
            contentDesc = stringResource(R.string.guides_grayscale),
            icon = Icons.Default.FilterBAndW,
            active = d.grayscale,
            modifier = Modifier.weight(1f),
        ) { controller.applyDisplay(d.copy(grayscale = !d.grayscale)) }
        CanvasQuickButton(
            label = stringResource(R.string.action_reset_view_short),
            contentDesc = stringResource(R.string.action_reset_view),
            icon = Icons.Default.CenterFocusStrong,
            active = false,
            modifier = Modifier.weight(1f),
            onClick = onResetView,
        )
    }
    CanvasStudioSection(controller.studio)
    StudioAidsSection(controller)
}

@Composable
private fun CanvasQuickButton(
    label: String,
    contentDesc: String,
    icon: ImageVector,
    active: Boolean,
    modifier: Modifier = Modifier,
    onClick: () -> Unit,
) {
    val shape = RoundedCornerShape(10.dp)
    val tint = if (active) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.Center,
        modifier = modifier
            .heightIn(min = 48.dp)
            .clip(shape)
            .background(if (active) EsquisseColors.StudioSelectedBg else EsquisseColors.StudioFloatingElevated)
            .border(if (active) 1.dp else 0.dp, if (active) EsquisseColors.StudioAccent else Color.Transparent, shape)
            .semantics { contentDescription = contentDesc }
            .clickable(role = Role.Button, onClick = onClick)
            .padding(horizontal = 8.dp),
    ) {
        Icon(icon, contentDescription = null, tint = tint, modifier = Modifier.size(16.dp))
        Spacer(Modifier.width(4.dp))
        Text(label, color = tint, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Fichiers (import / export)
// ---------------------------------------------------------------------------------------------------------------

@Composable
private fun FilesTab(controller: AtelierController, actions: AtelierActions) {
    SectionTitle(stringResource(R.string.files_import))
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(6.dp),
        modifier = Modifier.fillMaxWidth(),
    ) {
        Icon(
            Icons.Default.AddPhotoAlternate,
            contentDescription = null,
            tint = EsquisseColors.StudioMutedLight,
            modifier = Modifier.size(18.dp),
        )
        Text(
            stringResource(R.string.actions_photo),
            color = EsquisseColors.StudioPaperDefault,
            fontSize = 12.sp,
            modifier = Modifier.widthIn(min = 48.dp, max = 84.dp),
        )
        AtelierChip(stringResource(R.string.photo_normal), false, modifier = Modifier.weight(1f)) {
            actions.onPickPhoto(false)
        }
        AtelierChip(stringResource(R.string.photo_extract), false, modifier = Modifier.weight(1f)) {
            actions.onPickPhoto(true)
        }
    }
    FileActionRow(
        icon = Icons.Default.Description,
        label = stringResource(R.string.ux_vector_import_hint),
        onClick = actions.onImportDocument,
    )
    FileActionRow(
        icon = Icons.Default.Layers,
        label = stringResource(R.string.ux_vector_import_layer),
        onClick = actions.onImportSvgLayer,
    )
    FileActionRow(
        icon = Icons.Default.Layers,
        label = stringResource(R.string.peer_merge_action),
        onClick = actions.onMergePeer,
    )

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.files_export))
    var includeProof by rememberSaveable { mutableStateOf(false) }
    var embedXmp by rememberSaveable { mutableStateOf(false) }
    var hardwareAttestation by rememberSaveable { mutableStateOf(false) }
    var includeJournal by rememberSaveable { mutableStateOf(true) }
    var pendingPreflightFormat by remember { mutableStateOf<fr.pilmil.esquisse.export.ExportPreflightFormat?>(null) }
    var preflightWithPaper by rememberSaveable { mutableStateOf(true) }
    var showTemplatesDialog by remember { mutableStateOf(false) }
    var showComicBoardDialog by remember { mutableStateOf(false) }

    var pendingAuditReport by remember { mutableStateOf<fr.pilmil.esquisse.export.ExchangeExportAuditReport?>(null) }
    val executeExchangeExport: (ExportFormat) -> Unit = { format ->
        if (format == ExportFormat.ORA && includeProof) {
            controller.exportWithProvenance(
                format = ExportFormat.ORA,
                withPaper = preflightWithPaper,
                embedXmp = false,
                hardwareAttestation = hardwareAttestation,
            )
        } else {
            controller.export(format, withPaper = preflightWithPaper)
        }
    }
    pendingAuditReport?.let { report ->
        ExchangeExportWarningDialog(
            report = report,
            onDismiss = { pendingAuditReport = null },
            onProceed = {
                pendingAuditReport = null
                executeExchangeExport(report.format)
            },
        )
    }

    pendingPreflightFormat?.let { preflightFmt ->
        val input = controller.exportPreflightInput(withPaper = preflightWithPaper)
        val report = remember(preflightFmt, input) {
            fr.pilmil.esquisse.export.ExportPreflight.evaluate(preflightFmt, input)
        }
        ExportPreflightDialog(
            report = report,
            formats = fr.pilmil.esquisse.export.ExportPreflightFormat.entries,
            onSelectFormat = { pendingPreflightFormat = it },
            withPaper = preflightWithPaper,
            onWithPaperChange = { preflightWithPaper = it },
            onDismiss = { pendingPreflightFormat = null },
            onConfirm = {
                pendingPreflightFormat = null
                when (preflightFmt) {
                    fr.pilmil.esquisse.export.ExportPreflightFormat.PDF -> actions.onExportSheetPdf()
                    else -> {
                        val fmt = preflightFmt.toAtelierFormat() ?: return@ExportPreflightDialog
                        if (fmt == ExportFormat.ORA || fmt == ExportFormat.PSD) {
                            controller.prepareExchangeExportAudit(fmt) { report ->
                                if (report.hasWarnings) pendingAuditReport = report else executeExchangeExport(fmt)
                            }
                        } else if (includeProof && fmt == ExportFormat.PNG) {
                            controller.exportWithProvenance(
                                format = fmt,
                                withPaper = preflightWithPaper,
                                embedXmp = embedXmp,
                                hardwareAttestation = hardwareAttestation,
                            )
                        } else {
                            controller.export(fmt, withPaper = preflightWithPaper)
                        }
                    }
                }
            },
        )
    }

    if (showComicBoardDialog) {
        val cfg = controller.comicBoard
        val (pdfW, pdfH) = fr.pilmil.esquisse.atelier.ComicBoardConfig.pdfPagePoints(
            controller.physicalPaper,
            controller.canvasWidthPx,
            controller.canvasHeightPx,
        )
        AlertDialog(
            onDismissRequest = { showComicBoardDialog = false },
            shape = RoundedCornerShape(4.dp),
            tonalElevation = 0.dp,
            title = { Text(stringResource(R.string.ux_bd_title)) },
            text = {
                Column(
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier.verticalScroll(rememberScrollState()),
                ) {
                    SwitchRow(
                        label = stringResource(R.string.ux_bd_enable),
                        checked = cfg.enabled,
                        onChange = { controller.comicBoard = cfg.copy(enabled = it) },
                    )
                    Text(
                        text = stringResource(R.string.ux_bd_pdf_dims, pdfW, pdfH),
                        fontSize = 12.sp,
                        fontFamily = androidx.compose.ui.text.font.FontFamily.Monospace,
                    )
                    Text(stringResource(R.string.ux_bd_cols, cfg.cols), fontSize = 12.sp)
                    Slider(
                        value = cfg.cols.toFloat(),
                        onValueChange = { controller.comicBoard = cfg.copy(cols = kotlin.math.round(it).toInt()).normalized() },
                        valueRange = 1f..fr.pilmil.esquisse.atelier.ComicBoardConfig.MAX_COLS.toFloat(),
                        steps = fr.pilmil.esquisse.atelier.ComicBoardConfig.MAX_COLS - 2,
                    )
                    Text(stringResource(R.string.ux_bd_rows, cfg.rows), fontSize = 12.sp)
                    Slider(
                        value = cfg.rows.toFloat(),
                        onValueChange = { controller.comicBoard = cfg.copy(rows = kotlin.math.round(it).toInt()).normalized() },
                        valueRange = 1f..fr.pilmil.esquisse.atelier.ComicBoardConfig.MAX_ROWS.toFloat(),
                        steps = fr.pilmil.esquisse.atelier.ComicBoardConfig.MAX_ROWS - 2,
                    )
                    Text(stringResource(R.string.ux_bd_bleed, cfg.bleedMm), fontSize = 12.sp)
                    Slider(
                        value = cfg.bleedMm.toFloat(),
                        onValueChange = { controller.comicBoard = cfg.copy(bleedMm = kotlin.math.round(it).toInt()).normalized() },
                        valueRange = 0f..fr.pilmil.esquisse.atelier.ComicBoardConfig.MAX_BLEED_MM.toFloat(),
                    )
                    Text(stringResource(R.string.ux_bd_gutter, cfg.gutterMm), fontSize = 12.sp)
                    Slider(
                        value = cfg.gutterMm.toFloat(),
                        onValueChange = { controller.comicBoard = cfg.copy(gutterMm = kotlin.math.round(it).toInt()).normalized() },
                        valueRange = 0f..fr.pilmil.esquisse.atelier.ComicBoardConfig.MAX_GUTTER_MM.toFloat(),
                    )
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
                        AtelierChip(
                            label = stringResource(R.string.ux_bd_ltr),
                            selected = cfg.direction == fr.pilmil.esquisse.atelier.ReadingDirection.LEFT_TO_RIGHT,
                            modifier = Modifier.weight(1f),
                        ) {
                            controller.comicBoard = cfg.copy(direction = fr.pilmil.esquisse.atelier.ReadingDirection.LEFT_TO_RIGHT)
                        }
                        AtelierChip(
                            label = stringResource(R.string.ux_bd_rtl),
                            selected = cfg.direction == fr.pilmil.esquisse.atelier.ReadingDirection.RIGHT_TO_LEFT,
                            modifier = Modifier.weight(1f),
                        ) {
                            controller.comicBoard = cfg.copy(direction = fr.pilmil.esquisse.atelier.ReadingDirection.RIGHT_TO_LEFT)
                        }
                    }
                }
            },
            confirmButton = {
                TextButton(onClick = { showComicBoardDialog = false }) {
                    Text(stringResource(R.string.action_close))
                }
            },
        )
    }

    if (showTemplatesDialog) {
        val appContext = androidx.compose.ui.platform.LocalContext.current
        val store = remember(appContext) {
            fr.pilmil.esquisse.library.SheetTemplateStore(
                java.io.File(appContext.filesDir, fr.pilmil.esquisse.library.SheetTemplateStore.DIRECTORY),
            )
        }
        var templates by remember { mutableStateOf(store.list()) }
        AlertDialog(
            onDismissRequest = { showTemplatesDialog = false },
            shape = RoundedCornerShape(4.dp),
            tonalElevation = 0.dp,
            text = {
                Column(modifier = Modifier.verticalScroll(rememberScrollState())) {
                    SheetTemplatesPanel(
                        templates = templates,
                        onSave = { name ->
                            store.save(controller.buildSheetTemplate(name))
                            templates = store.list()
                        },
                        onApply = { showTemplatesDialog = false },
                        onDelete = { t ->
                            store.delete(t.id)
                            templates = store.list()
                        },
                    )
                }
            },
            confirmButton = {
                TextButton(onClick = { showTemplatesDialog = false }) {
                    Text(stringResource(R.string.action_close))
                }
            },
        )
    }

    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(6.dp),
        modifier = Modifier.fillMaxWidth(),
    ) {
        Icon(
            Icons.Default.Image,
            contentDescription = null,
            tint = EsquisseColors.StudioMutedLight,
            modifier = Modifier.size(18.dp),
        )
        Text(
            stringResource(R.string.files_export_image),
            color = EsquisseColors.StudioPaperDefault,
            fontSize = 12.sp,
            modifier = Modifier.widthIn(min = 48.dp, max = 84.dp),
        )
        AtelierChip(stringResource(R.string.export_png), false, modifier = Modifier.weight(1f)) {
            pendingPreflightFormat = fr.pilmil.esquisse.export.ExportPreflightFormat.PNG
        }
        AtelierChip(stringResource(R.string.export_jpg), false, modifier = Modifier.weight(1f)) {
            pendingPreflightFormat = fr.pilmil.esquisse.export.ExportPreflightFormat.JPG
        }
    }
    AtelierChip(stringResource(R.string.export_selection_png), false) {
        controller.exportSelectedRegion()
    }
    var namingRegion by remember { mutableStateOf(false) }
    AtelierChip(stringResource(R.string.export_region_save), false) { namingRegion = true }
    AtelierChip(stringResource(R.string.export_regions_all), false) { controller.exportSavedRegions() }
    if (namingRegion) {
        var name by remember { mutableStateOf("") }
        AlertDialog(
            onDismissRequest = { namingRegion = false },
            shape = RoundedCornerShape(4.dp),
            tonalElevation = 0.dp,
            title = { Text(stringResource(R.string.export_region_save)) },
            text = { TextField(value = name, onValueChange = { name = it.take(80) }, singleLine = true) },
            confirmButton = {
                TextButton(enabled = name.isNotBlank(), onClick = {
                    controller.saveExportRegion(name)
                    namingRegion = false
                }) { Text(stringResource(R.string.action_save)) }
            },
            dismissButton = {
                TextButton(onClick = { namingRegion = false }) { Text(stringResource(R.string.action_cancel)) }
            },
        )
    }
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(6.dp),
        modifier = Modifier.fillMaxWidth(),
    ) {
        Icon(
            Icons.Default.Layers,
            contentDescription = null,
            tint = EsquisseColors.StudioMutedLight,
            modifier = Modifier.size(18.dp),
        )
        Text(
            stringResource(R.string.files_export_layers),
            color = EsquisseColors.StudioPaperDefault,
            fontSize = 12.sp,
            modifier = Modifier.widthIn(min = 48.dp, max = 84.dp),
        )
        AtelierChip(stringResource(R.string.export_ora), false, modifier = Modifier.weight(1f)) {
            pendingPreflightFormat = fr.pilmil.esquisse.export.ExportPreflightFormat.ORA
        }
        AtelierChip(stringResource(R.string.export_psd), false, modifier = Modifier.weight(1f)) {
            pendingPreflightFormat = fr.pilmil.esquisse.export.ExportPreflightFormat.PSD
        }
    }

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    SectionTitle(stringResource(R.string.prov_export_section_title))
    SwitchRow(
        label = stringResource(R.string.prov_include_proof_switch),
        checked = includeProof,
        onChange = { includeProof = it },
    )
    Text(
        text = stringResource(R.string.prov_include_proof_note),
        color = EsquisseColors.StudioMutedLight,
        fontSize = 11.sp,
    )
    if (includeProof) {
        SwitchRow(
            label = stringResource(R.string.prov_embed_xmp_switch),
            checked = embedXmp,
            onChange = { embedXmp = it },
        )
        SwitchRow(
            label = stringResource(R.string.prov_hardware_attestation_switch),
            checked = hardwareAttestation,
            onChange = { hardwareAttestation = it },
        )
        Text(
            text = stringResource(R.string.prov_hardware_attestation_note),
            color = EsquisseColors.StudioMutedLight,
            fontSize = 11.sp,
        )
        SwitchRow(
            label = stringResource(R.string.prov_include_journal_switch),
            checked = includeJournal,
            onChange = { includeJournal = it },
        )
        FileActionRow(
            icon = Icons.Default.Archive,
            label = stringResource(R.string.prov_action_export_bundle),
            onClick = { actions.proof?.launchExportBundle?.invoke(includeJournal, hardwareAttestation) },
        )
        FileActionRow(
            icon = Icons.Default.Description,
            label = stringResource(R.string.prov_action_export_json),
            onClick = { actions.proof?.launchExportProofJson?.invoke(hardwareAttestation) },
        )
        FileActionRow(
            icon = Icons.Default.Archive,
            label = stringResource(R.string.prov_action_export_log),
            onClick = { actions.proof?.launchExportRawJournal?.invoke() },
        )
        FileActionRow(
            icon = Icons.Default.Description,
            label = stringResource(R.string.prov_action_export_tsq),
            onClick = { actions.proof?.launchExportTsq?.invoke(hardwareAttestation) },
        )
        FileActionRow(
            icon = Icons.Default.Description,
            label = stringResource(R.string.prov_action_import_receipt),
            onClick = { actions.proof?.launchImportReceipt?.invoke() },
        )
    }

    HorizontalDivider(color = EsquisseColors.StudioBorder)
    FileActionRow(
        icon = Icons.Default.Layers,
        label = stringResource(R.string.ux_gabarits_title),
        onClick = { showTemplatesDialog = true },
    )
    FileActionRow(
        icon = Icons.Default.Layers,
        label = stringResource(R.string.ux_bd_title),
        onClick = { showComicBoardDialog = true },
    )
    FileActionRow(
        icon = Icons.Default.Layers,
        label = stringResource(R.string.ux_vector_mode_svg),
        onClick = { pendingPreflightFormat = fr.pilmil.esquisse.export.ExportPreflightFormat.SVG },
    )
    FileActionRow(
        icon = Icons.Default.PictureAsPdf,
        label = stringResource(R.string.export_pdf_sheet),
        onClick = { pendingPreflightFormat = fr.pilmil.esquisse.export.ExportPreflightFormat.PDF },
    )
    FileActionRow(
        icon = Icons.Default.PictureAsPdf,
        label = stringResource(R.string.export_pdf_carnet),
        onClick = actions.onExportPdf,
    )
    FileActionRow(
        icon = Icons.Default.Movie,
        label = stringResource(R.string.export_timelapse),
        onClick = actions.onExportTimelapse,
    )
    FileActionRow(
        icon = Icons.Default.Archive,
        label = stringResource(R.string.export_journal),
        onClick = actions.onArchiveJournal,
    )
}

@Composable
private fun FileActionRow(
    icon: ImageVector,
    label: String,
    onClick: () -> Unit,
) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(10.dp),
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 48.dp)
            .clip(RoundedCornerShape(10.dp))
            .background(EsquisseColors.StudioFloatingElevated)
            .clickable(role = Role.Button, onClick = onClick)
            .padding(horizontal = 12.dp),
    ) {
        Icon(icon, contentDescription = null, tint = EsquisseColors.StudioPaperDefault, modifier = Modifier.size(18.dp))
        Text(label, color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp, modifier = Modifier.weight(1f))
        Icon(
            Icons.AutoMirrored.Filled.KeyboardArrowRight,
            contentDescription = null,
            tint = EsquisseColors.StudioMutedLight,
            modifier = Modifier.size(18.dp),
        )
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Éléments communs
// ---------------------------------------------------------------------------------------------------------------

@Composable
internal fun SectionTitle(text: String, modifier: Modifier = Modifier) {
    Text(
        text,
        color = EsquisseColors.StudioPaperDefault,
        fontSize = 13.sp,
        fontWeight = FontWeight.SemiBold,
        modifier = modifier.semantics { heading() },
    )
}

@Composable
internal fun SwitchRow(label: String, checked: Boolean, enabled: Boolean = true, onChange: (Boolean) -> Unit) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween,
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 48.dp)
            .toggleable(value = checked, enabled = enabled, role = Role.Switch, onValueChange = onChange),
    ) {
        Text(
            label,
            color = if (enabled) EsquisseColors.StudioPaperDefault else EsquisseColors.StudioDimmed,
            fontSize = 13.sp,
            modifier = Modifier.weight(1f).padding(end = 8.dp),
        )
        Switch(
            checked = checked,
            onCheckedChange = null,
            enabled = enabled,
            colors = studioSwitchColors(),
        )
    }
}

/** Transformer, lier et compositions, sur une seule rangée. */
@Composable
private fun LayerExtraActions(controller: AtelierController) {
    var affineEdit by remember { mutableStateOf<Pair<Int, FloatArray>?>(null) }
    var showCompositions by remember { mutableStateOf(false) }
    Row(
        horizontalArrangement = Arrangement.spacedBy(4.dp),
        modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
    ) {
        if (controller.activeLayerId > 0) {
            AtelierChip(stringResource(R.string.sel_transform), false) {
                val id = controller.activeLayerId
                controller.readRasterTransform(id) { affineEdit = id to it }
            }
        }
        SheetLinkAction(controller)
        AtelierChip(stringResource(R.string.visibility_compositions), false) {
            controller.loadVisibilityCompositions()
            showCompositions = true
        }
    }
    affineEdit?.let { (id, matrix) ->
        RasterTransformDialog(
            matrix = matrix,
            canvasWidth = controller.canvasWidthPx,
            canvasHeight = controller.canvasHeightPx,
            onDismiss = { affineEdit = null },
            onSave = {
                controller.setRasterTransform(id, it)
                affineEdit = null
            },
        )
    }
    if (showCompositions) {
        var name by remember { mutableStateOf("") }
        AlertDialog(
            onDismissRequest = { showCompositions = false },
            shape = RoundedCornerShape(4.dp),
            tonalElevation = 0.dp,
            title = { Text(stringResource(R.string.visibility_compositions)) },
            text = {
                Column(Modifier.verticalScroll(rememberScrollState())) {
                    controller.visibilityCompositionNames.forEach { saved ->
                        TextButton(onClick = {
                            controller.applyVisibilityComposition(saved)
                            showCompositions = false
                        }) { Text(saved) }
                    }
                    TextField(
                        value = name,
                        onValueChange = { name = it.take(80) },
                        label = { Text(stringResource(R.string.field_name)) },
                        singleLine = true,
                    )
                }
            },
            confirmButton = {
                TextButton(enabled = name.isNotBlank(), onClick = {
                    controller.saveVisibilityComposition(name)
                    showCompositions = false
                }) { Text(stringResource(R.string.action_save)) }
            },
            dismissButton = {
                TextButton(onClick = { showCompositions = false }) { Text(stringResource(R.string.action_cancel)) }
            },
        )
    }
}

@Composable
internal fun AtelierChip(
    label: String,
    selected: Boolean,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    corner: Dp = 10.dp,
    onClick: () -> Unit,
) = AtelierChipContent(label, selected, modifier, isChoice = false, enabled = enabled, corner = corner, onClick = onClick)

@Composable
internal fun AtelierChoiceChip(
    label: String,
    selected: Boolean,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    corner: Dp = 10.dp,
    onClick: () -> Unit,
) = AtelierChipContent(label, selected, modifier, isChoice = true, enabled = enabled, corner = corner, onClick = onClick)

@Composable
private fun AtelierChipContent(
    label: String,
    selected: Boolean,
    modifier: Modifier,
    isChoice: Boolean,
    enabled: Boolean = true,
    corner: Dp,
    onClick: () -> Unit,
) {
    val colors = MaterialTheme.colorScheme
    val chipShape = RoundedCornerShape(corner.coerceAtMost(4.dp))
    Row(
        horizontalArrangement = Arrangement.Center,
        verticalAlignment = Alignment.CenterVertically,
        modifier = modifier
            .heightIn(min = 48.dp)
            .clip(chipShape)
            .background(if (selected) colors.primaryContainer else colors.surfaceVariant)
            .border(
                width = if (selected) 1.dp else 0.dp,
                color = if (selected) colors.primary else Color.Transparent,
                shape = chipShape,
            )
            .then(if (isChoice) Modifier.semantics { this.selected = selected } else Modifier)
            .clickable(enabled = enabled, role = Role.Button, onClick = onClick)
            .padding(horizontal = 10.dp, vertical = 4.dp),
    ) {
        if (isChoice && selected) {
            Icon(
                Icons.Default.Check,
                contentDescription = null,
                tint = colors.onPrimaryContainer,
                modifier = Modifier.padding(end = 4.dp).size(12.dp),
            )
        }
        Text(
            text = label,
            color = when {
                !enabled -> colors.onSurfaceVariant.copy(alpha = 0.6f)
                selected -> colors.onPrimaryContainer
                else -> colors.onSurface
            },
            fontSize = 12.sp,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
            textAlign = TextAlign.Center,
        )
    }
}
