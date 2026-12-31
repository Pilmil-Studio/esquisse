package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.size
import androidx.compose.ui.semantics.heading
import androidx.annotation.StringRes
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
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
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.wrapContentHeight
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.MoreVert
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.WorkspaceFeature
import fr.pilmil.esquisse.atelier.WorkspaceMode
import fr.pilmil.esquisse.brush.AtelierBrushPreset
import fr.pilmil.esquisse.brush.BrushCatalog
import fr.pilmil.esquisse.brush.BrushFamily
import fr.pilmil.esquisse.brush.BrushFilterModel
import fr.pilmil.esquisse.engine.DeviceClass
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.prefs.BrushAdjustment
import fr.pilmil.esquisse.prefs.BrushEdgeStyle
import fr.pilmil.esquisse.prefs.BrushTipShape
import fr.pilmil.esquisse.prefs.CustomBrush
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

data class BrushDescriptor(
    val id: Int,
    @StringRes val nameRes: Int,
    val minSizePx: Float = 2f,
    val maxSizePx: Float = 64f,
    val defaultSizePx: Float = 16f,
    val defaultOpacity: Float = 1.0f,
    val defaultGrain: Float = 0.0f,
    val defaultHardness: Float = 0.70f,
    val defaultSpeedSensitivity: Float = 0.65f,
    val defaultEdgeStyle: BrushEdgeStyle = BrushEdgeStyle.ROUND,
    val defaultScatter: Float = 0.0f,
    val defaultTiltResponse: Float = 0.0f,
    val defaultFixedAspect: Float = 1.0f,
)

val ERASER_DESCRIPTOR: BrushDescriptor = BrushDescriptor(
    id = EsquisseConstants.BRUSH_ERASER,
    nameRes = R.string.tool_eraser,
    minSizePx = 2f,
    maxSizePx = 128f,
    defaultSizePx = 16f,
    defaultOpacity = 1.0f,
    defaultHardness = 0.75f,
)

val KNEADED_ERASER_DESCRIPTOR: BrushDescriptor = BrushDescriptor(
    id = EsquisseConstants.BRUSH_KNEADED_ERASER,
    nameRes = R.string.tool_kneaded_eraser,
    minSizePx = 4f,
    maxSizePx = 128f,
    defaultSizePx = 24f,
    defaultOpacity = 0.45f,
    defaultGrain = 0.35f,
    defaultHardness = 0.15f,
)

val ERASER_VARIANTS: List<BrushDescriptor> = listOf(
    ERASER_DESCRIPTOR,
    KNEADED_ERASER_DESCRIPTOR,
)

val ALL_BRUSHES: List<BrushDescriptor> = listOf(
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_PENCIL,
        nameRes = R.string.tool_pencil,
        minSizePx = 1f,
        maxSizePx = 32f,
        defaultSizePx = 4f,
        defaultOpacity = 0.90f,
        defaultGrain = 0.80f,
        defaultHardness = 0.62f,
        defaultSpeedSensitivity = 0.90f,
        defaultEdgeStyle = BrushEdgeStyle.SOFT,
        defaultTiltResponse = 0.80f,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_MECHANICAL_PENCIL,
        nameRes = R.string.tool_mechanical_pencil,
        minSizePx = 1f,
        maxSizePx = 16f,
        defaultSizePx = 2.5f,
        defaultOpacity = 0.95f,
        defaultGrain = 0.25f,
        defaultHardness = 0.78f,
        defaultSpeedSensitivity = 0.45f,
        defaultEdgeStyle = BrushEdgeStyle.SOFT,
        defaultTiltResponse = 0.15f,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_CHARCOAL,
        nameRes = R.string.tool_charcoal,
        minSizePx = 4f,
        maxSizePx = 96f,
        defaultSizePx = 22f,
        defaultOpacity = 0.85f,
        defaultGrain = 0.90f,
        defaultHardness = 0.35f,
        defaultSpeedSensitivity = 0.85f,
        defaultEdgeStyle = BrushEdgeStyle.SOFT,
        defaultTiltResponse = 0.90f,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_PEN,
        nameRes = R.string.tool_pen,
        minSizePx = 1f,
        maxSizePx = 24f,
        defaultSizePx = 3f,
        defaultOpacity = 1.0f,
        defaultGrain = 0.04f,
        defaultHardness = 0.88f,
        defaultSpeedSensitivity = 0.65f,
        defaultEdgeStyle = BrushEdgeStyle.TAPERED,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_G_PEN,
        nameRes = R.string.tool_g_pen,
        minSizePx = 1f,
        maxSizePx = 32f,
        defaultSizePx = 5f,
        defaultOpacity = 1.0f,
        defaultGrain = 0.0f,
        defaultHardness = 0.98f,
        defaultSpeedSensitivity = 0.90f,
        defaultEdgeStyle = BrushEdgeStyle.TAPERED,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_BRUSH_PEN,
        nameRes = R.string.tool_brush_pen,
        minSizePx = 2f,
        maxSizePx = 48f,
        defaultSizePx = 12f,
        defaultOpacity = 1.0f,
        defaultGrain = 0.0f,
        defaultHardness = 0.95f,
        defaultSpeedSensitivity = 0.85f,
        defaultEdgeStyle = BrushEdgeStyle.TAPERED,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_CALLIGRAPHY,
        nameRes = R.string.tool_calligraphy,
        minSizePx = 2f,
        maxSizePx = 64f,
        defaultSizePx = 14f,
        defaultOpacity = 1.0f,
        defaultGrain = 0.0f,
        defaultHardness = 0.94f,
        defaultSpeedSensitivity = 0.40f,
        defaultEdgeStyle = BrushEdgeStyle.ROUND,
        defaultFixedAspect = 0.28f,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_MARKER,
        nameRes = R.string.tool_marker,
        minSizePx = 4f,
        maxSizePx = 64f,
        defaultSizePx = 14f,
        defaultOpacity = 1.0f,
        defaultHardness = 0.90f,
        defaultSpeedSensitivity = 0.50f,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_BRUSH,
        nameRes = R.string.tool_brush,
        minSizePx = 2f,
        maxSizePx = 96f,
        defaultSizePx = 16f,
        defaultOpacity = 0.85f,
        defaultGrain = 0.28f,
        defaultHardness = 0.22f,
        defaultSpeedSensitivity = 0.68f,
        defaultEdgeStyle = BrushEdgeStyle.TAPERED,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_GOUACHE,
        nameRes = R.string.tool_gouache,
        minSizePx = 4f,
        maxSizePx = 128f,
        defaultSizePx = 24f,
        defaultOpacity = 0.95f,
        defaultGrain = 0.22f,
        defaultHardness = 0.68f,
        defaultSpeedSensitivity = 0.55f,
        defaultEdgeStyle = BrushEdgeStyle.SOFT,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_WATERCOLOR,
        nameRes = R.string.tool_watercolor,
        minSizePx = 8f,
        maxSizePx = 160f,
        defaultSizePx = 40f,
        defaultOpacity = 0.60f,
        defaultGrain = 0.20f,
        defaultHardness = 0.20f,
        defaultSpeedSensitivity = 0.65f,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_SOFT,
        nameRes = R.string.tool_soft_brush,
        minSizePx = 2f,
        maxSizePx = 96f,
        defaultSizePx = 24f,
        defaultOpacity = 0.60f,
        defaultHardness = 0.15f,
        defaultSpeedSensitivity = 0.60f,
        defaultTiltResponse = 0.60f,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_AIRBRUSH,
        nameRes = R.string.tool_airbrush,
        minSizePx = 12f,
        maxSizePx = 220f,
        defaultSizePx = 64f,
        defaultOpacity = 0.45f,
        defaultHardness = 0.0f,
        defaultSpeedSensitivity = 0.40f,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_SPLATTER,
        nameRes = R.string.tool_splatter,
        minSizePx = 4f,
        maxSizePx = 96f,
        defaultSizePx = 20f,
        defaultOpacity = 0.90f,
        defaultGrain = 0.10f,
        defaultHardness = 0.80f,
        defaultSpeedSensitivity = 0.50f,
        defaultScatter = 1.60f,
        defaultFixedAspect = 0.75f,
    ),
    BrushDescriptor(
        id = EsquisseConstants.BRUSH_SMUDGE,
        nameRes = R.string.tool_smudge,
        minSizePx = 4f,
        maxSizePx = 128f,
        defaultSizePx = 24f,
        defaultOpacity = 0.70f,
        defaultHardness = 0.35f,
        defaultSpeedSensitivity = 0.50f,
        defaultTiltResponse = 0.50f,
    ),
)

val ALL_BRUSHES_INCLUDING_ERASER: List<BrushDescriptor> = ALL_BRUSHES + ERASER_VARIANTS

fun getBrushDescriptor(brushId: Int): BrushDescriptor {
    if (brushId == EsquisseConstants.BRUSH_ERASER) return ERASER_DESCRIPTOR
    if (brushId == EsquisseConstants.BRUSH_KNEADED_ERASER) return KNEADED_ERASER_DESCRIPTOR
    return ALL_BRUSHES.firstOrNull { it.id == brushId } ?: ALL_BRUSHES.first()
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun BrushPopover(
    selectedBrushId: Int,
    selectedCustomBrushId: String?,
    isEraserActive: Boolean,
    previewColorArgb: Int,
    onOpenColors: () -> Unit,
    customBrushes: List<CustomBrush>,
    brushAdjustments: Map<Int, BrushAdjustment>,
    onSelectBrush: (Int) -> Unit,
    onSelectCustomBrush: (CustomBrush) -> Unit,
    onEditPreset: (BrushDescriptor) -> Unit,
    onCreateCustomBrush: () -> Unit,
    onEditCustomBrush: (CustomBrush) -> Unit,
    onDuplicateCustomBrush: (CustomBrush) -> Unit,
    onExportCustomBrush: (CustomBrush) -> Unit,
    onDeleteCustomBrush: (CustomBrush) -> Unit,
    onImportCustomBrush: () -> Unit,
    onExportBrushPack: () -> Unit,
    modifier: Modifier = Modifier,
    isAtelierMode: Boolean = false,
    deviceClass: DeviceClass = DeviceClass.MODEST,
    selectedExtendedBrushId: String? = null,
    onSelectExtendedBrush: (AtelierBrushPreset) -> Unit = {},
    onEditExtendedBrush: (AtelierBrushPreset) -> Unit = {},
    favoriteBrushKeys: Set<String> = emptySet(),
    recentBrushKeys: List<String> = emptyList(),
    onToggleFavoriteBrush: ((String) -> Unit)? = null,
    onRecordRecentBrush: ((String) -> Unit)? = null,
) {
    val colors = MaterialTheme.colorScheme
    val rawColor = Color(previewColorArgb)
    val strokeColor = if (rawColor.luminance() < 0.16f && colors.surface.luminance() < 0.5f) {
        EsquisseColors.StudioPaperDefault
    } else if (rawColor.luminance() > 0.84f && colors.surface.luminance() >= 0.5f) {
        EsquisseColors.StationeryInk
    } else {
        rawColor
    }
    val scrollState = rememberScrollState()
    val workspace = if (isAtelierMode) WorkspaceMode.ATELIER else WorkspaceMode.CARNET
    val byFamily = WorkspaceFeature.EXTENDED_BRUSHES.availableIn(workspace)
    val sections = remember(byFamily, deviceClass) { BrushCatalog.familySections(byFamily, deviceClass) }
    var familyFilter by rememberSaveable { mutableStateOf<BrushFamily?>(null) }
    var searchQuery by rememberSaveable { mutableStateOf("") }

    val customNames = customBrushes.associate { it.id to it.name }
    val presetNames = ALL_BRUSHES.associate { it.id to stringResource(it.nameRes) }
    val extendedPresets = sections.flatMap { it.extended }
    val extendedNames = extendedPresets.associate { it.id to stringResource(it.nameRes) }

    val resolveQuick: (String) -> QuickBrushEntry? = { key ->
        when {
            key.startsWith("p:") -> {
                val id = key.removePrefix("p:").toIntOrNull()
                val label = id?.let { presetNames[it] }
                if (id != null && label != null) {
                    QuickBrushEntry(
                        key = key,
                        label = label,
                        isSelected = !isEraserActive && selectedCustomBrushId == null &&
                            selectedExtendedBrushId == null && selectedBrushId == id,
                        onSelect = {
                            onRecordRecentBrush?.invoke(key)
                            onSelectBrush(id)
                        },
                    )
                } else null
            }
            key.startsWith("e:") -> {
                val id = key.removePrefix("e:")
                val preset = extendedPresets.firstOrNull { it.id == id }
                val label = extendedNames[id]
                if (preset != null && label != null) {
                    QuickBrushEntry(
                        key = key,
                        label = label,
                        isSelected = !isEraserActive && selectedCustomBrushId == null && selectedExtendedBrushId == id,
                        onSelect = {
                            onRecordRecentBrush?.invoke(key)
                            onSelectExtendedBrush(preset)
                        },
                    )
                } else null
            }
            key.startsWith("c:") -> {
                val id = key.removePrefix("c:")
                val custom = customBrushes.firstOrNull { it.id == id }
                val label = customNames[id]
                if (custom != null && label != null) {
                    QuickBrushEntry(
                        key = key,
                        label = label,
                        isSelected = !isEraserActive && selectedCustomBrushId == id,
                        onSelect = {
                            onRecordRecentBrush?.invoke(key)
                            onSelectCustomBrush(custom)
                        },
                    )
                } else null
            }
            else -> null
        }
    }
    val favoriteEntries = if (searchQuery.isBlank()) favoriteBrushKeys.mapNotNull(resolveQuick) else emptyList()
    val recentEntries = if (searchQuery.isBlank()) recentBrushKeys.mapNotNull(resolveQuick) else emptyList()
    val panelShape = RoundedCornerShape(4.dp)

    Surface(
        color = colors.surface,
        shape = panelShape,
        shadowElevation = 0.dp,
        tonalElevation = 0.dp,
        modifier = modifier
            .studioPanel(296.dp, panelShape)
            .studioPanelHeight(480.dp),
    ) {
        Column(
            verticalArrangement = Arrangement.spacedBy(4.dp),
            modifier = Modifier
                .verticalScroll(scrollState)
                .padding(10.dp),
        ) {
            AtelierChip(stringResource(R.string.color_swatch), false, onClick = onOpenColors)
            BrushSearchField(query = searchQuery, onQueryChange = { searchQuery = it })
            if (favoriteEntries.isNotEmpty()) {
                QuickBrushStrip(stringResource(R.string.brush_section_favorites), favoriteEntries)
            }
            if (recentEntries.isNotEmpty()) {
                QuickBrushStrip(stringResource(R.string.brush_section_recents), recentEntries)
            }
            // Une brosse de l'Atelier reste active au retour dans le Carnet, où elle n'est pas dans la liste : on la nomme.
            val keptPreset = if (byFamily || selectedCustomBrushId != null) null else BrushCatalog.findExtendedBrush(selectedExtendedBrushId)
            if (keptPreset != null) {
                BrushListHeading(stringResource(R.string.brush_kept_from_atelier))
                ExtendedBrushRow(keptPreset, !isEraserActive, strokeColor, onSelectExtendedBrush, onEditExtendedBrush)
            }
            val visibleCustoms = customBrushes.filter { BrushFilterModel.matches(it.name, searchQuery) }
            if (visibleCustoms.isNotEmpty()) {
                BrushListHeading(stringResource(R.string.brush_section_custom))
                visibleCustoms.forEach { custom ->
                    val isSelected = !isEraserActive && selectedCustomBrushId == custom.id
                    val base = getBrushDescriptor(custom.basePresetId)
                    var menuOpen by remember(custom.id) { mutableStateOf(false) }
                    val cKey = BrushFilterModel.customKey(custom.id)

                    Box {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            BrushRowItem(
                                name = custom.name,
                                isSelected = isSelected,
                                onClick = {
                                    onRecordRecentBrush?.invoke(cKey)
                                    onSelectCustomBrush(custom)
                                },
                                onLongClick = { menuOpen = true },
                                modifier = Modifier.weight(1f),
                            ) { previewModifier ->
                                BrushStrokePreview(base, custom.adjustment, strokeColor, previewModifier)
                            }
                            if (onToggleFavoriteBrush != null) {
                                BrushFavoriteButton(custom.name, cKey in favoriteBrushKeys) {
                                    onToggleFavoriteBrush(cKey)
                                }
                            }
                            IconButton(onClick = { menuOpen = true }) {
                                Icon(
                                    Icons.Default.MoreVert,
                                    contentDescription = stringResource(R.string.ux_brush_options, custom.name),
                                    tint = EsquisseColors.StudioPaperDefault,
                                )
                            }
                        }
                        DropdownMenu(
                            expanded = menuOpen,
                            onDismissRequest = { menuOpen = false },
                        ) {
                            DropdownMenuItem(
                                text = { Text(stringResource(R.string.brush_action_edit)) },
                                onClick = {
                                    menuOpen = false
                                    onEditCustomBrush(custom)
                                },
                            )
                            DropdownMenuItem(
                                text = { Text(stringResource(R.string.brush_action_duplicate)) },
                                onClick = {
                                    menuOpen = false
                                    onDuplicateCustomBrush(custom)
                                },
                            )
                            DropdownMenuItem(
                                text = { Text(stringResource(R.string.brush_action_export)) },
                                onClick = {
                                    menuOpen = false
                                    onExportCustomBrush(custom)
                                },
                            )
                            DropdownMenuItem(
                                text = { Text(stringResource(R.string.brush_action_delete)) },
                                onClick = {
                                    menuOpen = false
                                    onDeleteCustomBrush(custom)
                                },
                            )
                        }
                    }
                }
                HorizontalDivider(
                    color = EsquisseColors.StudioBorder,
                    modifier = Modifier.padding(vertical = 4.dp),
                )
            }

            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalArrangement = Arrangement.spacedBy(4.dp),
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 2.dp, vertical = 2.dp),
            ) {
                Surface(
                    color = colors.primaryContainer,
                    shape = panelShape,
                    shadowElevation = 0.dp,
                    tonalElevation = 0.dp,
                    modifier = Modifier
                        .heightIn(min = 48.dp)
                        .clip(panelShape)
                        .clickable(role = Role.Button, onClick = onCreateCustomBrush),
                ) {
                    Text(
                        text = stringResource(R.string.brush_new),
                        color = colors.onPrimaryContainer,
                        fontSize = 12.sp,
                        fontWeight = FontWeight.SemiBold,
                        modifier = Modifier
                            .wrapContentHeight(Alignment.CenterVertically)
                            .padding(horizontal = 10.dp, vertical = 8.dp),
                    )
                }
                Surface(
                    color = colors.surfaceVariant,
                    shape = panelShape,
                    shadowElevation = 0.dp,
                    tonalElevation = 0.dp,
                    modifier = Modifier
                        .heightIn(min = 48.dp)
                        .clip(panelShape)
                        .clickable(role = Role.Button, onClick = onImportCustomBrush),
                ) {
                    Text(
                        text = stringResource(R.string.brush_import_batch),
                        color = colors.onSurface,
                        fontSize = 12.sp,
                        modifier = Modifier
                            .wrapContentHeight(Alignment.CenterVertically)
                            .padding(horizontal = 10.dp, vertical = 8.dp),
                    )
                }
                if (customBrushes.isNotEmpty()) BrushPackExportButton(onExportBrushPack)
            }

            HorizontalDivider(
                thickness = 1.dp,
                color = colors.outlineVariant,
                modifier = Modifier.padding(vertical = 4.dp),
            )

            BrushListHeading(stringResource(R.string.brush_section_presets))

            val essentialRow: @Composable (BrushDescriptor) -> Unit = { brush ->
                val brushName = stringResource(brush.nameRes)
                if (BrushFilterModel.matches(brushName, searchQuery)) {
                    val isSelected = !isEraserActive && selectedCustomBrushId == null &&
                        selectedExtendedBrushId == null && selectedBrushId == brush.id
                    val adjustment = brushAdjustments[brush.id] ?: BrushAdjustment()
                    val pKey = BrushFilterModel.presetKey(brush.id)
                    Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                        BrushRowItem(
                            name = brushName,
                            isSelected = isSelected,
                            onClick = {
                                onRecordRecentBrush?.invoke(pKey)
                                onSelectBrush(brush.id)
                            },
                            onEdit = { onEditPreset(brush) },
                            modifier = Modifier.weight(1f),
                        ) { previewModifier ->
                            BrushStrokePreview(brush, adjustment, strokeColor, previewModifier)
                        }
                        if (onToggleFavoriteBrush != null) {
                            BrushFavoriteButton(brushName, pKey in favoriteBrushKeys) {
                                onToggleFavoriteBrush(pKey)
                            }
                        }
                    }
                }
            }
            val activeSections = sections.filter { familyFilter == null || it.family == familyFilter }
            val anyMatch = visibleCustoms.isNotEmpty() || if (!byFamily) {
                ALL_BRUSHES.any { BrushFilterModel.matches(stringResource(it.nameRes), searchQuery) }
            } else {
                activeSections.any { section ->
                    section.essentials.any { BrushFilterModel.matches(stringResource(it.nameRes), searchQuery) } ||
                        section.extended.any { BrushFilterModel.matches(stringResource(it.nameRes), searchQuery) }
                }
            }
            if (!anyMatch && searchQuery.isNotBlank()) {
                Text(
                    text = stringResource(R.string.brush_search_empty),
                    color = EsquisseColors.StudioMutedLight,
                    fontSize = 12.sp,
                    modifier = Modifier.padding(horizontal = 8.dp, vertical = 10.dp),
                )
            }
            if (!byFamily) {
                val core = remember { ALL_BRUSHES.filter { it.id in BrushCatalog.CARNET_CORE_BRUSH_IDS } }
                val others = remember { ALL_BRUSHES.filterNot { it.id in BrushCatalog.CARNET_CORE_BRUSH_IDS } }
                core.forEach { essentialRow(it) }
                if (others.isNotEmpty()) {
                    CollapsibleSection(
                        title = stringResource(R.string.brush_section_other_essentials),
                        summary = stringResource(R.string.brush_count_fmt, others.size),
                        stateKey = "carnet-other-brushes",
                    ) {
                        others.forEach { essentialRow(it) }
                    }
                }
            } else {
                Row(
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    modifier = Modifier
                        .fillMaxWidth()
                        .horizontalScroll(rememberScrollState())
                        .padding(horizontal = 4.dp, vertical = 2.dp),
                ) {
                    FamilyFilterChip(
                        label = stringResource(R.string.brush_family_all),
                        selected = familyFilter == null,
                        onClick = { familyFilter = null },
                    )
                    BrushFamily.entries.forEach { family ->
                        FamilyFilterChip(
                            label = stringResource(family.labelRes),
                            selected = familyFilter == family,
                            onClick = { familyFilter = family },
                        )
                    }
                }
                if (!BrushCatalog.isExtendedCatalogEnabled(byFamily, deviceClass)) {
                    Text(
                        stringResource(R.string.brush_extended_unavailable),
                        color = colors.onSurfaceVariant,
                        fontSize = 12.sp,
                        modifier = Modifier.padding(horizontal = 8.dp),
                    )
                }
                activeSections.forEach { section ->
                    val matchingEssentials = section.essentials.filter {
                        BrushFilterModel.matches(stringResource(it.nameRes), searchQuery)
                    }
                    val matchingExtended = section.extended.filter {
                        BrushFilterModel.matches(stringResource(it.nameRes), searchQuery)
                    }
                    if (matchingEssentials.isNotEmpty() || matchingExtended.isNotEmpty()) {
                        BrushListHeading(stringResource(section.family.labelRes), colors.primary)
                        matchingEssentials.forEach { essentialRow(it) }
                        matchingExtended.forEach { preset ->
                            val eKey = BrushFilterModel.extendedKey(preset.id)
                            val eName = stringResource(preset.nameRes)
                            Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                                ExtendedBrushRow(
                                    preset = preset,
                                    selected = !isEraserActive && selectedCustomBrushId == null && selectedExtendedBrushId == preset.id,
                                    strokeColor = strokeColor,
                                    onSelect = {
                                        onRecordRecentBrush?.invoke(eKey)
                                        onSelectExtendedBrush(it)
                                    },
                                    onEdit = onEditExtendedBrush,
                                    modifier = Modifier.weight(1f),
                                )
                                if (onToggleFavoriteBrush != null) {
                                    BrushFavoriteButton(eName, eKey in favoriteBrushKeys) {
                                        onToggleFavoriteBrush(eKey)
                                    }
                                }
                            }
                        }
                    }
                    HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
                }
            }
        }
    }
}

@Composable
private fun BrushListHeading(text: String, color: Color = MaterialTheme.colorScheme.onSurfaceVariant) {
    Text(
        text = text.uppercase(),
        color = color,
        fontFamily = FontFamily.Monospace,
        fontSize = 11.sp,
        letterSpacing = 0.08.em,
        fontWeight = FontWeight.SemiBold,
        modifier = Modifier.padding(horizontal = 8.dp, vertical = 6.dp).semantics { heading() },
    )
}

@Composable
private fun ExtendedBrushRow(
    preset: AtelierBrushPreset,
    selected: Boolean,
    strokeColor: Color,
    onSelect: (AtelierBrushPreset) -> Unit,
    onEdit: (AtelierBrushPreset) -> Unit,
    modifier: Modifier = Modifier,
) {
    val desc = remember(preset.id) { preset.toBrushDescriptor() }
    BrushRowItem(
        name = stringResource(preset.nameRes),
        isSelected = selected,
        badge = stringResource(R.string.brush_badge_atelier),
        onClick = { onSelect(preset) },
        onEdit = { onEdit(preset) },
        modifier = modifier,
    ) { previewModifier ->
        BrushStrokePreview(desc, preset.adjustment, strokeColor, previewModifier)
    }
}

@Composable
private fun FamilyFilterChip(
    label: String,
    selected: Boolean,
    onClick: () -> Unit,
) {
    val colors = MaterialTheme.colorScheme
    val shape = RoundedCornerShape(4.dp)
    Surface(
        color = if (selected) colors.primaryContainer else colors.surfaceVariant,
        shape = shape,
        shadowElevation = 0.dp,
        tonalElevation = 0.dp,
        modifier = Modifier
            .heightIn(min = 48.dp)
            .clip(shape)
            .border(
                width = if (selected) 1.dp else 0.dp,
                color = if (selected) colors.primary else Color.Transparent,
                shape = shape,
            )
            .selectable(selected, role = Role.Tab, onClick = onClick),
    ) {
        Text(
            text = label,
            color = if (selected) colors.onPrimaryContainer else colors.onSurface,
            fontSize = 12.sp,
            fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
            maxLines = 1,
            modifier = Modifier.wrapContentHeight(Alignment.CenterVertically).padding(horizontal = 10.dp, vertical = 5.dp),
        )
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun BrushRowItem(
    name: String,
    isSelected: Boolean,
    onClick: () -> Unit,
    onLongClick: (() -> Unit)? = null,
    /** Réglage de la brosse : bouton visible, repris par l'appui long. */
    onEdit: (() -> Unit)? = null,
    badge: String? = null,
    modifier: Modifier = Modifier,
    previewContent: @Composable (Modifier) -> Unit,
) {
    val colors = MaterialTheme.colorScheme
    val rowShape = RoundedCornerShape(4.dp)
    val rowModifier = modifier
        .fillMaxWidth()
        .heightIn(min = 48.dp)
        .semantics { selected = isSelected }
        .clip(rowShape)
        .background(if (isSelected) colors.primaryContainer else Color.Transparent)
        .border(
            width = if (isSelected) 1.dp else 0.dp,
            color = if (isSelected) colors.primary else Color.Transparent,
            shape = rowShape,
        )
        .combinedClickable(
            role = Role.Button,
            onClick = onClick,
            onLongClick = onLongClick ?: onEdit,
        )

    if (largeText()) {
        Column(
            modifier = rowModifier.padding(
                start = 10.dp,
                end = 10.dp,
                top = 6.dp,
                bottom = if (onEdit == null) 6.dp else 2.dp,
            ),
        ) {
            BrushRowLabel(name = name, isSelected = isSelected, badge = badge)
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.fillMaxWidth(),
            ) {
                previewContent(Modifier.weight(1f).height(34.dp))
                if (onEdit != null) {
                    BrushEditButton(name = name, onEdit = onEdit)
                }
            }
        }
    } else {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            modifier = rowModifier.padding(start = 10.dp, end = if (onEdit == null) 10.dp else 0.dp),
        ) {
            Column(modifier = Modifier.weight(2f)) {
                BrushRowLabel(name = name, isSelected = isSelected, badge = badge)
            }
            Spacer(modifier = Modifier.width(8.dp))
            previewContent(Modifier.weight(1f).height(34.dp))
            if (onEdit != null) {
                BrushEditButton(name = name, onEdit = onEdit)
            }
        }
    }
}

@Composable
private fun BrushRowLabel(
    name: String,
    isSelected: Boolean,
    badge: String?,
) {
    val colors = MaterialTheme.colorScheme
    Text(
        text = name,
        color = if (isSelected) colors.onPrimaryContainer else colors.onSurface,
        fontSize = 13.sp,
        fontWeight = if (isSelected) FontWeight.SemiBold else FontWeight.Normal,
        maxLines = 2,
        overflow = TextOverflow.Ellipsis,
    )
    if (badge != null) {
        Text(
            text = badge.uppercase(),
            color = if (isSelected) colors.onPrimaryContainer else colors.primary,
            fontFamily = FontFamily.Monospace,
            fontSize = 11.sp,
            letterSpacing = 0.08.em,
        )
    }
}

@Composable
private fun BrushEditButton(name: String, onEdit: () -> Unit) {
    IconButton(onClick = onEdit, modifier = Modifier.size(48.dp)) {
        Icon(
            Icons.Default.Tune,
            contentDescription = stringResource(R.string.brush_edit_named, name),
            tint = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.size(18.dp),
        )
    }
}

internal fun DrawScope.drawEffectiveBrushPreview(
    base: BrushDescriptor,
    adjustment: BrushAdjustment,
    color: Color,
) {
    val dryTip = adjustment.tipShape == BrushTipShape.DRY
    val grain = maxOf(adjustment.grain ?: base.defaultGrain, if (dryTip) 0.8f else 0f)
    val hardness = adjustment.hardness ?: base.defaultHardness
    val edge = adjustment.edgeStyle ?: base.defaultEdgeStyle
    val scatter = adjustment.scatter ?: base.defaultScatter
    val aspect = adjustment.fixedAspect ?: base.defaultFixedAspect

    val w = size.width
    val h = size.height
    val p0x = w * 0.06f
    val p0y = h * 0.62f
    val p1x = w * 0.30f
    val p1y = h * -0.14f
    val p2x = w * 0.70f
    val p2y = h * 1.18f
    val p3x = w * 0.94f
    val p3y = h * 0.38f
    fun bezier(t: Float): Offset {
        val u = 1f - t
        val u2 = u * u
        val t2 = t * t
        val w0 = u2 * u
        val w1 = 3f * u2 * t
        val w2 = 3f * u * t2
        val w3 = t2 * t
        return Offset(
            w0 * p0x + w1 * p1x + w2 * p2x + w3 * p3x,
            w0 * p0y + w1 * p1y + w2 * p2y + w3 * p3y,
        )
    }

    if (base.id == EsquisseConstants.BRUSH_SMUDGE) {
        val steps = (w / 2.5f).toInt().coerceIn(48, 140)
        for (i in 0..steps) {
            val t = i / steps.toFloat()
            val pos = bezier(t)
            val fade = (1f - t * 0.82f).coerceIn(0.08f, 1f)
            val r = (h * 0.23f) * (1f - 0.25f * t)
            drawCircle(
                brush = Brush.radialGradient(
                    colors = listOf(color.copy(alpha = 0.24f * fade), Color.Transparent),
                    center = pos,
                    radius = r,
                ),
                radius = r,
                center = pos,
            )
        }
        return
    }

    if (base.id == EsquisseConstants.BRUSH_WATERCOLOR && adjustment.tipShape == null) {
        val path = Path().apply {
            moveTo(p0x, p0y)
            cubicTo(p1x, p1y, p2x, p2y, p3x, p3y)
        }
        drawPath(
            path = path,
            color = color.copy(alpha = 0.24f),
            style = Stroke(width = (h * 0.34f).coerceAtLeast(4f), cap = StrokeCap.Round, join = StrokeJoin.Round),
        )
        drawPath(
            path = path,
            color = color.copy(alpha = 0.38f),
            style = Stroke(width = (h * 0.20f).coerceAtLeast(2f), cap = StrokeCap.Round, join = StrokeJoin.Round),
        )
        return
    }

    val maxR = when (base.id) {
        EsquisseConstants.BRUSH_AIRBRUSH -> h * 0.26f
        EsquisseConstants.BRUSH_SOFT -> h * 0.24f
        EsquisseConstants.BRUSH_CHARCOAL -> h * 0.19f
        EsquisseConstants.BRUSH_GOUACHE -> h * 0.18f
        EsquisseConstants.BRUSH_MECHANICAL_PENCIL -> h * 0.08f
        else -> h * 0.14f
    }.coerceAtLeast(1.0.dp.toPx())

    // Espacement adaptatif proportionnel au rayon pour éliminer l'effet de perles.
    val stepPx = (maxR * 0.22f).coerceIn(1.0f, 2.2f)
    val approxLen = (w * 1.15f).coerceAtLeast(24f)
    val steps = if (scatter > 0.2f) 48 else (approxLen / stepPx).toInt().coerceIn(56, 220)

    for (i in 0..steps) {
        val t = i / steps.toFloat()
        val taper = when (edge) {
            BrushEdgeStyle.ROUND -> 1f
            BrushEdgeStyle.SOFT -> sin(t * PI).toFloat().coerceIn(0.45f, 1f)
            BrushEdgeStyle.TAPERED -> sin(t * PI).toFloat().coerceIn(0.12f, 1f)
        }
        val pos = bezier(t)
        val jx = if (scatter > 0.05f) cos(i * 2.3f) * scatter * maxR * 0.8f else 0f
        val jy = if (scatter > 0.05f) sin(i * 3.1f) * scatter * maxR * 0.7f else 0f
        val cx = pos.x + jx
        val cy = (pos.y + jy).coerceIn(1.5f, h - 1.5f)
        val tipScale = if (dryTip) 0.86f + 0.14f * sin(i * 1.9f) else 1f
        val r = (maxR * taper * tipScale).coerceAtLeast(0.8f)
        val grainNoise = if (grain > 0.08f) {
            0.5f + 0.5f * sin(i * 0.9f + cos(i * 1.7f) * 1.5f)
        } else {
            1f
        }
        val grainAlpha = if (grain > 0.08f) 1f - grain * 0.35f * (1f - grainNoise) else 1f
        val baseAlpha = (base.defaultOpacity * grainAlpha * if (steps > 60) 0.65f else 0.85f).coerceIn(0.12f, 1f)

        if (adjustment.tipShape == BrushTipShape.FLAT || adjustment.tipShape == BrushTipShape.SQUARE) {
            val halfHeight = (r * aspect).coerceAtLeast(0.75f)
            rotate(degrees = 45f, pivot = Offset(cx, cy)) {
                if (adjustment.tipShape == BrushTipShape.FLAT) {
                    for (stripe in -1..1) {
                        drawRect(
                            color = color.copy(alpha = baseAlpha * 0.65f),
                            topLeft = Offset(cx - r, cy + stripe * halfHeight * 0.55f - halfHeight * 0.15f),
                            size = Size(r * 2f, halfHeight * 0.3f),
                        )
                    }
                } else {
                    drawRect(
                        color = color.copy(alpha = baseAlpha),
                        topLeft = Offset(cx - r, cy - halfHeight),
                        size = Size(r * 2f, halfHeight * 2f),
                    )
                }
            }
        } else if (aspect < 0.7f) {
            rotate(degrees = 45f, pivot = Offset(cx, cy)) {
                drawOval(
                    color = color.copy(alpha = baseAlpha),
                    topLeft = Offset(cx - r, cy - r * aspect),
                    size = Size(r * 2f, (r * 2f * aspect).coerceAtLeast(1.2f)),
                )
            }
        } else if (hardness < 0.35f) {
            val haloR = r * (1.35f - hardness)
            drawCircle(
                brush = Brush.radialGradient(
                    colors = listOf(color.copy(alpha = baseAlpha * 0.32f), Color.Transparent),
                    center = Offset(cx, cy),
                    radius = haloR,
                ),
                radius = haloR,
                center = Offset(cx, cy),
            )
        } else {
            drawCircle(
                color = color.copy(alpha = baseAlpha),
                radius = r,
                center = Offset(cx, cy),
            )
        }
    }
}
