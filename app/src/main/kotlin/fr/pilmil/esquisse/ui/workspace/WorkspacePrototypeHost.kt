package fr.pilmil.esquisse.ui.workspace

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.MoreVert
import androidx.compose.material.icons.filled.Star
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.prefs.Handedness
import fr.pilmil.esquisse.prefs.PanelSide
import fr.pilmil.esquisse.prefs.PinnedPanel
import fr.pilmil.esquisse.prefs.QuickMenuAction
import fr.pilmil.esquisse.prefs.WorkspaceLayout
import fr.pilmil.esquisse.prefs.WorkspaceLayoutStore
import fr.pilmil.esquisse.ui.ALL_BRUSHES
import fr.pilmil.esquisse.ui.ColorPopover
import fr.pilmil.esquisse.ui.EsquisseColors
import fr.pilmil.esquisse.ui.getBrushDescriptor
import fr.pilmil.esquisse.ui.quickMenuIcon
import fr.pilmil.esquisse.ui.quickMenuLabelRes
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch

private val PANEL_WIDTH = 340.dp
private val TARGET = 48.dp

/**
 * Prototype du lot G : bande de favoris, raccourcis existants et un panneau épinglé.
 * Superposé à la toile (aucun recadrage) ; composé seulement quand l'interrupteur est allumé.
 * Les valeurs d'état de dessin arrivent par fournisseurs, lues ici seulement.
 */
@Composable
fun WorkspacePrototypeHost(
    store: WorkspaceLayoutStore,
    controller: AtelierController,
    handedness: Handedness,
    quickSlots: List<QuickMenuAction>,
    activeBrushProvider: () -> Int,
    colorProvider: () -> Int,
    previousColorProvider: () -> Int,
    recentColors: List<Int>,
    onSelectBrush: (Int) -> Unit,
    onColorPreview: (Int) -> Unit,
    onColorCommit: (Int) -> Unit,
    onQuickAction: (QuickMenuAction) -> Unit,
    /** Un menu de la barre est ouvert : le panneau épinglé se retire pour ne pas le recouvrir. */
    hidePinned: Boolean = false,
) {
    val scope = rememberCoroutineScope()
    var layout by remember { mutableStateOf(WorkspaceLayout.DEFAULT) }
    LaunchedEffect(store) { layout = store.layout.first() }
    fun update(next: WorkspaceLayout) {
        layout = next
        scope.launch { store.saveLayout(next) }
    }

    val tablet = workspaceFormFactor(LocalConfiguration.current.screenWidthDp) == WorkspaceFormFactor.TABLET
    var sheetPanel by remember { mutableStateOf<PinnedPanel?>(null) }
    var showResults by remember { mutableStateOf(false) }
    val side = resolvePanelSide(layout.side, handedness)
    BackHandler(enabled = sheetPanel != null) { sheetPanel = null }

    fun onPanelButton(panel: PinnedPanel) {
        val current = if (tablet) layout.pinned else sheetPanel
        if (current == panel) {
            if (tablet) update(layout.withPinned(null)) else sheetPanel = null
            return
        }
        if (current != null) WorkspaceTrial.switched()
        WorkspaceTrial.opened(panel)
        if (!tablet) sheetPanel = panel
        update(layout.withPinned(panel))
    }

    val body: @Composable (PinnedPanel, () -> Unit) -> Unit = { panel, done ->
        WorkspacePanelBody(
            panel = panel,
            layout = layout,
            onLayout = ::update,
            controller = controller,
            activeBrushProvider = activeBrushProvider,
            colorProvider = colorProvider,
            previousColorProvider = previousColorProvider,
            recentColors = recentColors,
            onSelectBrush = { onSelectBrush(it); done() },
            onColorPreview = onColorPreview,
            onColorCommit = { onColorCommit(it); done() },
        )
    }

    Box(modifier = Modifier.fillMaxSize()) {
        if (tablet) {
            layout.pinned?.takeIf { !hidePinned }?.let { panel ->
                Box(
                    modifier = Modifier
                        .align(if (side == PanelSide.LEFT) Alignment.CenterStart else Alignment.CenterEnd)
                        .statusBarsPadding()
                        .padding(top = 64.dp, bottom = 88.dp, start = 8.dp, end = 8.dp)
                        .width(PANEL_WIDTH)
                        .verticalScroll(rememberScrollState()),
                ) { body(panel) {} }
            }
        }
        Column(
            horizontalAlignment = Alignment.CenterHorizontally,
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .navigationBarsPadding()
                .padding(start = 8.dp, end = 8.dp, bottom = 8.dp),
        ) {
            sheetPanel?.takeIf { !tablet }?.let { panel ->
                Surface(
                    color = EsquisseColors.StudioFloatingBg,
                    shape = RoundedCornerShape(20.dp),
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(max = 420.dp)
                        .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(20.dp)),
                ) {
                    Column {
                        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
                            IconButton(onClick = { sheetPanel = null }, modifier = Modifier.size(TARGET)) {
                                Icon(
                                    Icons.Default.Close,
                                    contentDescription = stringResource(R.string.ux_g_close),
                                    tint = EsquisseColors.StudioPaperDefault,
                                )
                            }
                        }
                        Box(
                            contentAlignment = Alignment.TopCenter,
                            modifier = Modifier.fillMaxWidth().verticalScroll(rememberScrollState()),
                        ) { body(panel) { sheetPanel = null } }
                    }
                }
                Box(Modifier.size(8.dp))
            }
            WorkspaceStrip(
                layout = layout,
                tablet = tablet,
                quickSlots = quickSlots,
                openPanel = if (tablet) layout.pinned else sheetPanel,
                activeBrushProvider = activeBrushProvider,
                colorProvider = colorProvider,
                onSelectBrush = { WorkspaceTrial.favoriteUsed(); onSelectBrush(it) },
                onColorCommit = { WorkspaceTrial.favoriteUsed(); onColorCommit(it) },
                onQuickAction = onQuickAction,
                onPanel = ::onPanelButton,
                onChangeSide = {
                    WorkspaceTrial.switched()
                    update(layout.withSide(side.opposite()))
                },
                onRestore = {
                    sheetPanel = null
                    update(layout.restored())
                },
                onResults = { showResults = true },
            )
        }
    }
    if (showResults) WorkspaceResultsDialog(onDismiss = { showResults = false })
}

@Composable
private fun WorkspaceStrip(
    layout: WorkspaceLayout,
    tablet: Boolean,
    quickSlots: List<QuickMenuAction>,
    openPanel: PinnedPanel?,
    activeBrushProvider: () -> Int,
    colorProvider: () -> Int,
    onSelectBrush: (Int) -> Unit,
    onColorCommit: (Int) -> Unit,
    onQuickAction: (QuickMenuAction) -> Unit,
    onPanel: (PinnedPanel) -> Unit,
    onChangeSide: () -> Unit,
    onRestore: () -> Unit,
    onResults: () -> Unit,
) {
    val activeBrush = activeBrushProvider()
    val activeColor = colorProvider()
    var menuOpen by remember { mutableStateOf(false) }
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(18.dp),
        modifier = Modifier.border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp)),
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(4.dp),
            modifier = Modifier.horizontalScroll(rememberScrollState()).padding(4.dp),
        ) {
            quickSlots.take(WorkspaceLayout.MAX_FAVORITES).forEach { action ->
                IconButton(onClick = { onQuickAction(action) }, modifier = Modifier.size(TARGET)) {
                    Icon(
                        quickMenuIcon(action),
                        contentDescription = stringResource(quickMenuLabelRes(action)),
                        tint = EsquisseColors.StudioPaperDefault,
                    )
                }
            }
            layout.favoriteBrushes.forEach { id ->
                val name = stringResource(getBrushDescriptor(id).nameRes)
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .heightIn(min = TARGET)
                        .widthIn(min = TARGET, max = 96.dp)
                        .clip(RoundedCornerShape(12.dp))
                        .background(EsquisseColors.StudioFloatingElevated)
                        .border(
                            1.dp,
                            if (id == activeBrush) EsquisseColors.StudioAccent else EsquisseColors.StudioBorder,
                            RoundedCornerShape(12.dp),
                        )
                        .selectable(selected = id == activeBrush, role = Role.RadioButton) { onSelectBrush(id) }
                        .padding(horizontal = 8.dp),
                ) {
                    Text(name, color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
            }
            layout.favoriteColors.forEach { argb ->
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .size(TARGET)
                        .selectable(selected = argb == activeColor, role = Role.RadioButton) { onColorCommit(argb) },
                ) {
                    Box(
                        Modifier
                            .size(32.dp)
                            .clip(CircleShape)
                            .background(Color(argb))
                            .border(
                                if (argb == activeColor) 2.dp else 1.dp,
                                if (argb == activeColor) EsquisseColors.StudioAccent else EsquisseColors.StudioBorder,
                                CircleShape,
                            ),
                    )
                }
            }
            PinnedPanel.entries.forEach { panel ->
                val label = stringResource(panelLabelRes(panel))
                val selected = openPanel == panel
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .heightIn(min = TARGET)
                        .clip(RoundedCornerShape(12.dp))
                        .background(if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioFloatingElevated)
                        .selectable(selected = selected, role = Role.Tab) { onPanel(panel) }
                        .padding(horizontal = 12.dp),
                ) {
                    Text(
                        label,
                        color = if (selected) Color.Black else EsquisseColors.StudioPaperDefault,
                        fontSize = 12.sp,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1,
                    )
                }
            }
            Box {
                IconButton(onClick = { menuOpen = true }, modifier = Modifier.size(TARGET)) {
                    Icon(
                        Icons.Default.MoreVert,
                        contentDescription = stringResource(R.string.ux_g_more),
                        tint = EsquisseColors.StudioPaperDefault,
                    )
                }
                DropdownMenu(expanded = menuOpen, onDismissRequest = { menuOpen = false }) {
                    if (tablet) {
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.ux_g_side)) },
                            onClick = { menuOpen = false; onChangeSide() },
                        )
                    }
                    DropdownMenuItem(
                        text = { Text(stringResource(R.string.ux_g_restore)) },
                        onClick = { menuOpen = false; onRestore() },
                    )
                    DropdownMenuItem(
                        text = { Text(stringResource(R.string.ux_g_results)) },
                        onClick = { menuOpen = false; onResults() },
                    )
                }
            }
        }
    }
}

private fun panelLabelRes(panel: PinnedPanel): Int = when (panel) {
    PinnedPanel.BRUSHES -> R.string.ux_g_panel_brushes
    PinnedPanel.COLOR -> R.string.ux_g_panel_color
    PinnedPanel.LAYERS -> R.string.ux_g_panel_layers
}

@Composable
private fun WorkspacePanelBody(
    panel: PinnedPanel,
    layout: WorkspaceLayout,
    onLayout: (WorkspaceLayout) -> Unit,
    controller: AtelierController,
    activeBrushProvider: () -> Int,
    colorProvider: () -> Int,
    previousColorProvider: () -> Int,
    recentColors: List<Int>,
    onSelectBrush: (Int) -> Unit,
    onColorPreview: (Int) -> Unit,
    onColorCommit: (Int) -> Unit,
) {
    when (panel) {
        PinnedPanel.BRUSHES -> PanelSurface {
            val active = activeBrushProvider()
            ALL_BRUSHES.forEach { brush ->
                val name = stringResource(brush.nameRes)
                val fav = brush.id in layout.favoriteBrushes
                val canToggle = layout.canAddFavoriteBrush(brush.id)
                Row(verticalAlignment = Alignment.CenterVertically) {
                    SelectableLabel(name, brush.id == active, Modifier.weight(1f)) { onSelectBrush(brush.id) }
                    IconButton(
                        onClick = { onLayout(layout.toggleFavoriteBrush(brush.id)) },
                        enabled = canToggle,
                        modifier = Modifier.size(TARGET).alpha(if (canToggle) 1f else 0.4f),
                    ) {
                        Icon(
                            Icons.Default.Star,
                            contentDescription = stringResource(
                                if (fav) R.string.ux_g_fav_brush_remove else R.string.ux_g_fav_brush_add,
                                name,
                            ),
                            tint = if (fav) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight,
                        )
                    }
                }
            }
            if (layout.favoriteBrushes.size >= WorkspaceLayout.MAX_FAVORITES) {
                Text(stringResource(R.string.ux_g_fav_full), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)
            }
        }
        PinnedPanel.COLOR -> Column(horizontalAlignment = Alignment.CenterHorizontally) {
            val color = colorProvider()
            ColorPopover(
                currentColorArgb = color,
                previousColorArgb = previousColorProvider(),
                recentColors = recentColors,
                onColorPreview = onColorPreview,
                onColorCommitted = onColorCommit,
            )
            val fav = color in layout.favoriteColors
            val canToggle = layout.canAddFavoriteColor(color)
            TextButton(
                onClick = { onLayout(layout.toggleFavoriteColor(color)) },
                enabled = canToggle,
                modifier = Modifier.heightIn(min = TARGET),
            ) {
                Text(
                    stringResource(
                        when {
                            fav -> R.string.ux_g_fav_color_remove
                            canToggle -> R.string.ux_g_fav_color_add
                            else -> R.string.ux_g_fav_full
                        },
                    ),
                    color = EsquisseColors.StudioAccent,
                )
            }
        }
        PinnedPanel.LAYERS -> PanelSurface {
            LaunchedEffect(Unit) { controller.refreshLayers(withThumbs = false) }
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    stringResource(R.string.atelier_tab_layers),
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.weight(1f),
                )
                IconButton(onClick = { controller.addLayer() }, modifier = Modifier.size(TARGET)) {
                    Icon(
                        Icons.Default.Add,
                        stringResource(R.string.layer_add),
                        tint = EsquisseColors.StudioAccent,
                    )
                }
            }
            controller.layers.asReversed().forEach { layer ->
                val active = layer.id == controller.activeLayerId
                SelectableLabel(layer.name, active, Modifier.fillMaxWidth()) { controller.selectLayer(layer.id) }
            }
        }
    }
}

@Composable
private fun PanelSurface(content: @Composable () -> Unit) {
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(20.dp),
        tonalElevation = 6.dp,
        modifier = Modifier
            .width(PANEL_WIDTH)
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(20.dp)),
    ) {
        Column(modifier = Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) { content() }
    }
}

@Composable
private fun WorkspaceResultsDialog(onDismiss: () -> Unit) {
    val counts = WorkspaceTrial.counts
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = EsquisseColors.StudioFloatingElevated,
        title = { Text(stringResource(R.string.ux_g_results), color = EsquisseColors.StudioPaperDefault) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text(stringResource(R.string.ux_g_results_opens, counts.panelOpens), color = EsquisseColors.StudioPaperDefault)
                Text(stringResource(R.string.ux_g_results_switches, counts.switches), color = EsquisseColors.StudioPaperDefault)
                Text(stringResource(R.string.ux_g_results_favorites, counts.favoriteUses), color = EsquisseColors.StudioPaperDefault)
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss, modifier = Modifier.heightIn(min = TARGET)) {
                Text(stringResource(R.string.ux_g_close), color = EsquisseColors.StudioAccent)
            }
        },
        dismissButton = {
            TextButton(onClick = { WorkspaceTrial.reset() }, modifier = Modifier.heightIn(min = TARGET)) {
                Text(stringResource(R.string.ux_g_results_reset), color = EsquisseColors.StudioAccent)
            }
        },
    )
}

@Composable
private fun SelectableLabel(text: String, selected: Boolean, modifier: Modifier, onClick: () -> Unit) {
    Box(
        contentAlignment = Alignment.CenterStart,
        modifier = modifier
            .heightIn(min = TARGET)
            .selectable(selected = selected, role = Role.RadioButton, onClick = onClick)
            .padding(horizontal = 8.dp),
    ) {
        Text(
            text,
            color = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
            fontSize = 14.sp,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
    }
}
