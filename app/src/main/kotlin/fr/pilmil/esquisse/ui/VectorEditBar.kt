package fr.pilmil.esquisse.ui

import androidx.compose.foundation.border
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.Delete
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.VectorEditState
import fr.pilmil.esquisse.atelier.VectorPathOps
import fr.pilmil.esquisse.engine.VectorPathData
import kotlin.math.roundToInt

/** Actions sur le calque vectoriel en cours d'édition : gomme d'intersection, puis celles du chemin choisi. */
@Composable
internal fun VectorEditBar(
    controller: AtelierController,
    path: VectorPathData?,
    selectedNode: Int,
    eraserActive: Boolean,
    activeColorArgb: Int,
    simplifyTolerancePx: Float,
    onEraserChange: (Boolean) -> Unit,
    onNodeChange: (Int) -> Unit,
    onDone: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val shape = RoundedCornerShape(4.dp)
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = shape,
        tonalElevation = 0.dp,
        shadowElevation = 0.dp,
        modifier = modifier.border(1.dp, EsquisseColors.StudioBorder, shape),
    ) {
        Column(
            horizontalAlignment = Alignment.CenterHorizontally,
            modifier = Modifier.padding(horizontal = 10.dp, vertical = 6.dp),
        ) {
            if (path == null) {
                Text(
                    stringResource(if (eraserActive) R.string.aids_vector_eraser_hint else R.string.ux_vector_hint),
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 12.sp,
                )
            }
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(4.dp),
                modifier = Modifier.horizontalScroll(rememberScrollState()),
            ) {
                AtelierChip(stringResource(R.string.aids_vector_eraser), eraserActive) { onEraserChange(!eraserActive) }
                if (path != null && !eraserActive) {
                    PathActions(controller, path, selectedNode, activeColorArgb, simplifyTolerancePx, onNodeChange)
                }
                TextButton(onClick = onDone, modifier = Modifier.heightIn(min = 48.dp)) {
                    Text(
                        stringResource(R.string.ux_vector_done),
                        color = EsquisseColors.StudioAccent,
                        fontWeight = FontWeight.SemiBold,
                    )
                }
            }
        }
    }
}

@Composable
private fun PathActions(
    controller: AtelierController,
    path: VectorPathData,
    selectedNode: Int,
    activeColorArgb: Int,
    simplifyTolerancePx: Float,
    onNodeChange: (Int) -> Unit,
) {
    fun commit(next: VectorPathData) {
        if (next != path) controller.commitVectorPathUpdate(next)
    }
    val widthDownCd = stringResource(R.string.ux_vector_width_down)
    val widthUpCd = stringResource(R.string.ux_vector_width_up)
    val fillCd = stringResource(R.string.ux_vector_toggle_fill)
    val deleteCd = stringResource(R.string.ux_vector_delete_path)
    IconButton(
        onClick = { commit(VectorEditState.setStrokeWidth(path, path.strokeWidth - 2f)) },
        modifier = Modifier.size(48.dp).semantics { contentDescription = widthDownCd },
    ) {
        Icon(Icons.Default.Remove, null, tint = EsquisseColors.StudioPaperDefault)
    }
    Text(
        stringResource(R.string.ux_vector_width_fmt, path.strokeWidth.roundToInt()),
        color = EsquisseColors.StudioPaperDefault,
        fontSize = 12.sp,
    )
    IconButton(
        onClick = { commit(VectorEditState.setStrokeWidth(path, path.strokeWidth + 2f)) },
        modifier = Modifier.size(48.dp).semantics { contentDescription = widthUpCd },
    ) {
        Icon(Icons.Default.Add, null, tint = EsquisseColors.StudioPaperDefault)
    }
    AtelierChip(stringResource(R.string.aids_vector_color), false) {
        commit(VectorEditState.setStrokeColor(path, activeColorArgb or 0xFF000000.toInt()))
    }
    AtelierChip(stringResource(R.string.aids_vector_point_add), false) {
        val (next, index) = VectorPathOps.insertNode(path, selectedNode)
        if (index >= 0) {
            onNodeChange(index)
            commit(next)
        }
    }
    AtelierChip(stringResource(R.string.aids_vector_point_remove), false, enabled = selectedNode >= 0) {
        onNodeChange(-1)
        commit(VectorEditState.removeNode(path, selectedNode))
    }
    AtelierChip(stringResource(R.string.aids_vector_simplify), false) {
        onNodeChange(-1)
        commit(VectorPathOps.simplify(path, simplifyTolerancePx))
    }
    if (path.nodes.size >= VectorEditState.MIN_NODE_COUNT_CLOSED) {
        AtelierChip(
            stringResource(if (path.closed) R.string.ux_vector_open_path else R.string.ux_vector_close_path),
            path.closed,
        ) { commit(VectorEditState.toggleClosed(path)) }
        IconButton(
            onClick = { commit(VectorEditState.toggleFill(path, activeColorArgb)) },
            modifier = Modifier.size(48.dp).semantics {
                contentDescription = fillCd
                selected = path.fillArgb != 0
            },
        ) {
            Icon(
                Icons.Default.FormatColorFill,
                null,
                tint = if (path.fillArgb != 0) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
            )
        }
    }
    IconButton(
        onClick = { controller.removeSelectedVectorPath() },
        modifier = Modifier.size(48.dp).semantics { contentDescription = deleteCd },
    ) {
        Icon(Icons.Default.Delete, null, tint = EsquisseColors.StudioDanger)
    }
}
