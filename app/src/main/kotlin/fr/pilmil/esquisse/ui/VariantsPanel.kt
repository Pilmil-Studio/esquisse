package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.height
import androidx.compose.ui.semantics.heading
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.text.format.Formatter
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Delete
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TextField
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.LinkableLayer
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.VariantNode
import fr.pilmil.esquisse.library.sheetDiskBytes
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/** Actions du panneau Variantes, branchées par l'écran de dessin. */
class VariantActions(
    val onOpen: (FeuilletEntry) -> Unit,
    val onNewHere: () -> Unit,
    val onRename: (FeuilletEntry, String) -> Unit,
    val onAdopt: (FeuilletEntry) -> Unit,
    val onDelete: (FeuilletEntry) -> Unit,
    val onTrace: (FeuilletEntry) -> Unit,
)

/**
 * Panneau Variantes (retour d'essai : « un truc style fork Git qu'on puisse utiliser ») : l'arbre des branches du
 * feuillet, l'actuelle en évidence ; ouvrir (checkout), renommer, adopter, comparer en transparence, supprimer.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun VariantsPanel(
    tree: List<VariantNode>,
    currentId: String,
    actions: VariantActions,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
    onBoardExport: ((java.io.File) -> Unit)? = null,
    onRenderPreview: (suspend (FeuilletEntry) -> Bitmap?)? = null,
    onLoadLayers: (suspend (FeuilletEntry) -> List<LinkableLayer>)? = null,
    onTransferLayer: ((FeuilletEntry, LinkableLayer, String) -> Unit)? = null,
) {
    val thumbs = remember { mutableStateMapOf<String, Bitmap>() }
    val sizes = remember { mutableStateMapOf<String, Long>() }
    val context = LocalContext.current
    LaunchedEffect(tree) {
        for (node in tree) sizes[node.entry.meta.id] = withContext(Dispatchers.IO) { sheetDiskBytes(node.entry.dir) }
    }
    LaunchedEffect(tree) {
        for (node in tree) {
            val id = node.entry.meta.id
            if (thumbs.containsKey(id)) continue
            val bmp = withContext(Dispatchers.IO) {
                runCatching {
                    val f = node.entry.thumbFile
                    if (f.isFile) BitmapFactory.decodeFile(f.absolutePath, BitmapFactory.Options().apply { inSampleSize = 4 }) else null
                }.getOrNull()
            }
            if (bmp != null) thumbs[id] = bmp
        }
    }
    var renaming by remember { mutableStateOf<FeuilletEntry?>(null) }
    var openSwipe by remember { mutableStateOf<Pair<String, SwipeSide>?>(null) }
    var deleting by remember { mutableStateOf<FeuilletEntry?>(null) }
    var adopting by remember { mutableStateOf<FeuilletEntry?>(null) }
    val byId = remember(tree) { tree.associate { it.entry.meta.id to it.entry } }
    var boardOpen by remember { mutableStateOf(false) }
    var sideBySideOpen by remember { mutableStateOf(false) }
    var transferSource by remember { mutableStateOf<FeuilletEntry?>(null) }
    val root = tree.firstOrNull()?.entry
    if (boardOpen && root != null && onBoardExport != null) {
        VariantBoardDialog(root, tree.map { it.entry }, onBoardExport) { boardOpen = false }
    }
    if (sideBySideOpen && tree.size > 1) {
        VariantSideBySideDialog(
            variants = tree.map { it.entry },
            currentId = currentId,
            onDismiss = { sideBySideOpen = false },
            onRenderPreview = onRenderPreview,
            onLoadLayers = onLoadLayers,
            onTransferLayer = onTransferLayer,
        )
    }
    transferSource?.let { src ->
        if (onLoadLayers != null && onTransferLayer != null) {
            val label = branchLabel(src)
            VariantTransferLayerDialog(
                source = src,
                branchName = label,
                onLoadLayers = onLoadLayers,
                onPick = { layer ->
                    transferSource = null
                    onTransferLayer(src, layer, label)
                },
                onDismiss = { transferSource = null },
            )
        }
    }


    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(18.dp),
        modifier = modifier
            .widthIn(max = 520.dp)
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp)),
    ) {
        Column(modifier = Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Icon(Icons.Default.AccountTree, null, tint = EsquisseColors.StudioAccent, modifier = Modifier.size(20.dp))
                Text(
                    stringResource(R.string.variants_title),
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 15.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.weight(1f).padding(start = 8.dp).semantics { heading() },
                )
                if (tree.size > 1) {
                    AtelierChip(stringResource(R.string.variants_side_by_side), sideBySideOpen, onClick = { sideBySideOpen = true })
                }
                if (onBoardExport != null && tree.size > 1) {
                    AtelierChip(stringResource(R.string.variant_board), boardOpen, onClick = { boardOpen = true })
                }
                AtelierChip(stringResource(R.string.history_close), false, onClick = onClose)
            }
            Text(
                stringResource(R.string.variants_explain),
                color = EsquisseColors.StudioMutedLight,
                fontSize = 12.sp,
            )
            if (tree.size > 1) {
                Text(
                    stringResource(R.string.variants_compare_explain),
                    color = EsquisseColors.StudioMutedLight,
                    fontSize = 12.sp,
                )
            }
            if (sizes.isNotEmpty()) {
                val total = Formatter.formatShortFileSize(context, tree.sumOf { sizes[it.entry.meta.id] ?: 0L })
                Text(
                    stringResource(R.string.variants_size_total_fmt, total),
                    color = EsquisseColors.StudioMutedLight,
                    fontFamily = FontFamily.Monospace,
                    fontSize = 11.sp,
                )
            }
            Column(
                verticalArrangement = Arrangement.spacedBy(4.dp),
                modifier = Modifier
                    .heightIn(max = minOf(420f, LocalConfiguration.current.screenHeightDp * 0.5f).dp)
                    .verticalScroll(rememberScrollState()),
            ) {
                tree.forEach { node ->
                    val e = node.entry
                    val isCurrent = e.meta.id == currentId
                    val parentTitle = e.meta.parentId?.let { byId[it] }?.let { branchLabel(it) }
                    // Glisser : vers la droite comparer en transparence, vers la gauche supprimer (variantes non ouvertes).
                    SwipeRevealRow(
                        open = if (openSwipe?.first == e.meta.id) openSwipe?.second else null,
                        onOpenChange = { side -> openSwipe = side?.let { e.meta.id to it } },
                        minHeight = 60.dp,
                        startActions = if (isCurrent) emptyList() else listOf(
                            SwipeRowAction(Icons.Default.Compare, stringResource(R.string.variants_compare), EsquisseColors.StudioAccent) {
                                actions.onTrace(e)
                            },
                        ),
                        endActions = if (isCurrent || !e.meta.isVariant) emptyList() else listOf(
                            SwipeRowAction(Icons.Default.Delete, stringResource(R.string.variants_delete), EsquisseColors.StudioDanger) {
                                deleting = e
                            },
                        ),
                    ) {
                        VariantRow(
                            node = node,
                            parentTitle = parentTitle,
                            thumb = thumbs[e.meta.id],
                            diskSize = sizes[e.meta.id]?.let { Formatter.formatShortFileSize(context, it) },
                            isCurrent = isCurrent,
                            onOpen = { if (!isCurrent) actions.onOpen(e) },
                        )
                    }
                    if (isCurrent) {
                        FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(6.dp),
                            verticalArrangement = Arrangement.spacedBy(6.dp),
                            modifier = Modifier.padding(start = (18 * node.depth + 56).dp, bottom = 4.dp),
                        ) {
                            AtelierChip(stringResource(R.string.variants_new_here), true, onClick = actions.onNewHere)
                            if (e.meta.isVariant) {
                                AtelierChip(stringResource(R.string.variants_rename), false) { renaming = e }
                                AtelierChip(stringResource(R.string.variants_adopt), false) { adopting = e }
                            }
                        }
                    } else {
                        FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(6.dp),
                            verticalArrangement = Arrangement.spacedBy(6.dp),
                            modifier = Modifier.padding(start = (18 * node.depth + 56).dp, bottom = 4.dp),
                        ) {
                            AtelierChip(stringResource(R.string.variants_open), false) { actions.onOpen(e) }
                            AtelierChip(stringResource(R.string.variants_compare), false) { actions.onTrace(e) }
                            if (onLoadLayers != null && onTransferLayer != null) {
                                AtelierChip(stringResource(R.string.variants_transfer_layer), false) { transferSource = e }
                            }
                            if (e.meta.isVariant) {
                                AtelierChip(stringResource(R.string.variants_delete), false) { deleting = e }
                            }
                        }
                    }
                }
            }
        }
    }

    renaming?.let { e ->
        var name by remember(e.meta.id) { mutableStateOf(e.meta.branchName ?: "") }
        AlertDialog(
            onDismissRequest = { renaming = null },
            title = { Text(stringResource(R.string.variants_rename)) },
            text = {
                TextField(value = name, onValueChange = { name = it.take(60) }, singleLine = true)
            },
            confirmButton = {
                TextButton(onClick = { actions.onRename(e, name); renaming = null }) { Text(stringResource(R.string.action_save)) }
            },
            dismissButton = { TextButton(onClick = { renaming = null }) { Text(stringResource(R.string.action_cancel)) } },
        )
    }
    adopting?.let { e ->
        AlertDialog(
            onDismissRequest = { adopting = null },
            title = { Text(stringResource(R.string.variants_adopt_title)) },
            text = { Text(stringResource(R.string.variants_adopt_body, branchLabel(e))) },
            confirmButton = {
                TextButton(onClick = { actions.onAdopt(e); adopting = null }) { Text(stringResource(R.string.variants_adopt)) }
            },
            dismissButton = { TextButton(onClick = { adopting = null }) { Text(stringResource(R.string.action_cancel)) } },
        )
    }
    deleting?.let { e ->
        AlertDialog(
            onDismissRequest = { deleting = null },
            title = { Text(stringResource(R.string.variants_delete)) },
            text = { Text(stringResource(R.string.variants_delete_body, branchLabel(e))) },
            confirmButton = {
                TextButton(onClick = { actions.onDelete(e); deleting = null }) { Text(stringResource(R.string.variants_delete)) }
            },
            dismissButton = { TextButton(onClick = { deleting = null }) { Text(stringResource(R.string.action_cancel)) } },
        )
    }
}

/** Nom affiché d'une branche : son nom de variante, sinon le titre du feuillet (l'original). */
@Composable
fun branchLabel(e: FeuilletEntry): String =
    e.meta.branchName ?: if (e.meta.isVariant) e.meta.title else stringResource(R.string.variants_original_fmt, e.meta.title)

@Composable
private fun VariantRow(
    node: VariantNode,
    parentTitle: String?,
    thumb: Bitmap?,
    diskSize: String?,
    isCurrent: Boolean,
    onOpen: () -> Unit,
) {
    val accent = EsquisseColors.StudioAccent
    val line = EsquisseColors.StudioBorder
    val shape = RoundedCornerShape(12.dp)
    Row(
        verticalAlignment = Alignment.CenterVertically,
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 60.dp)
            .height(IntrinsicSize.Min)
            .clip(shape)
            .background(if (isCurrent) Color(0xFF3A372E) else EsquisseColors.StudioFloatingBg)
            .border(if (isCurrent) 1.dp else 0.dp, if (isCurrent) accent else Color.Transparent, shape)
            .semantics { selected = isCurrent }
            .clickable(role = Role.Button, onClick = onOpen)
            .padding(end = 8.dp),
    ) {
        // Trait de l'arbre façon `git log --graph` : └ vers le point de la branche.
        Canvas(modifier = Modifier.width((18 * node.depth + 18).dp).heightIn(min = 56.dp).fillMaxHeight()) {
            val step = 18.dp.toPx()
            val cy = size.height / 2f
            val dotX = step * node.depth + step / 2f
            if (node.depth > 0) {
                val px = step * (node.depth - 1) + step / 2f
                drawLine(line, Offset(px, 0f), Offset(px, if (node.isLast) cy else size.height), strokeWidth = 2.dp.toPx())
                drawLine(line, Offset(px, cy), Offset(dotX, cy), strokeWidth = 2.dp.toPx())
            }
            drawCircle(if (isCurrent) accent else line, radius = 5.dp.toPx(), center = Offset(dotX, cy))
        }
        Box(
            modifier = Modifier
                .size(44.dp)
                .clip(RoundedCornerShape(6.dp))
                .background(EsquisseColors.StudioPaperDefault),
        ) {
            if (thumb != null) {
                Image(thumb.asImageBitmap(), null, contentScale = ContentScale.Crop, modifier = Modifier.size(44.dp))
            }
        }
        Column(modifier = Modifier.weight(1f).padding(start = 10.dp)) {
            Text(
                branchLabel(node.entry),
                color = if (isCurrent) accent else EsquisseColors.StudioPaperDefault,
                fontSize = 13.sp,
                fontWeight = if (isCurrent) FontWeight.SemiBold else FontWeight.Normal,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            val sub = when {
                isCurrent -> stringResource(R.string.variants_you_are_here)
                parentTitle != null -> stringResource(R.string.variants_from_fmt, node.entry.meta.forkStep, parentTitle)
                else -> stringResource(R.string.variants_main_line)
            }
            Text(sub, color = EsquisseColors.StudioMutedLight, fontSize = 12.sp, maxLines = 2)
            diskSize?.let {
                Text(it, color = EsquisseColors.StudioMutedLight, fontFamily = FontFamily.Monospace, fontSize = 11.sp)
            }
        }
    }
}

/**
 * Pastille sous la barre quand le feuillet a des variantes ou en est une : rappelle où l'on est et ouvre le panneau.
 */
@Composable
fun VariantChip(label: String, count: Int, onClick: () -> Unit, modifier: Modifier = Modifier) {
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(16.dp),
        modifier = modifier
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(16.dp))
            .clip(RoundedCornerShape(16.dp))
            .clickable(role = Role.Button, onClick = onClick),
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier.heightIn(min = 48.dp).padding(horizontal = 12.dp),
        ) {
            Icon(Icons.Default.CallSplit, null, tint = EsquisseColors.StudioAccent, modifier = Modifier.size(16.dp))
            Text(label, color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            if (count > 0) {
                Text(
                    stringResource(R.string.variants_count_fmt, count + 1),
                    color = EsquisseColors.StudioMutedLight,
                    fontSize = 12.sp,
                )
            }
        }
    }
}
