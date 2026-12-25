package fr.pilmil.esquisse.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Close
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import kotlin.math.roundToInt

/** Ce que produit un glissement vertical de la poignée. */
internal enum class SheetDrag { EXPAND, REDUCE, CLOSE, NONE }

/** Hauteurs de la feuille basse : assez pour travailler, sans jamais couvrir plus de 55 % de la toile. */
internal object SheetLayout {
    const val REDUCED_FRACTION = 0.40f
    const val EXPANDED_FRACTION = 0.55f

    fun heightDp(screenHeightDp: Int, expanded: Boolean): Int =
        (screenHeightDp * if (expanded) EXPANDED_FRACTION else REDUCED_FRACTION).roundToInt()

    /** [dragPx] positif vers le bas ; sous [thresholdPx], le geste est ignoré. */
    fun afterDrag(expanded: Boolean, dragPx: Float, thresholdPx: Float): SheetDrag = when {
        dragPx <= -thresholdPx -> if (expanded) SheetDrag.NONE else SheetDrag.EXPAND
        dragPx >= thresholdPx -> if (expanded) SheetDrag.REDUCE else SheetDrag.CLOSE
        else -> SheetDrag.NONE
    }
}

/**
 * Feuille basse du téléphone pour les panneaux de l'écran de dessin : la toile reste visible et utilisable au-dessus.
 * La poignée se glisse ou se touche (réduire, agrandir) ; la croix ferme.
 */
@Composable
internal fun StudioBottomSheet(
    title: String,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
    headerAction: @Composable () -> Unit = {},
    content: @Composable () -> Unit,
) {
    var expanded by rememberSaveable { mutableStateOf(true) }
    val height = SheetLayout.heightDp(LocalConfiguration.current.screenHeightDp, expanded).dp
    val shape = RoundedCornerShape(topStart = 22.dp, topEnd = 22.dp)
    val expandedState = rememberUpdatedState(expanded)
    val close = rememberUpdatedState(onClose)
    val gripLabel = stringResource(R.string.sheet_grip)
    val state = stringResource(if (expanded) R.string.sheet_state_expanded else R.string.sheet_state_reduced)
    Surface(
        color = EsquisseColors.StudioInk,
        shape = shape,
        modifier = modifier
            .fillMaxWidth()
            .border(1.dp, EsquisseColors.StudioBorder, shape),
    ) {
        Column(modifier = Modifier.navigationBarsPadding().imePadding().heightIn(max = height)) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.fillMaxWidth().padding(start = 4.dp, end = 4.dp),
            ) {
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .size(48.dp)
                        .clip(RoundedCornerShape(12.dp))
                        .clickable(role = Role.Button) { expanded = !expanded }
                        .pointerInput(Unit) {
                            var total = 0f
                            detectVerticalDragGestures(
                                onDragStart = { total = 0f },
                                onDragEnd = {
                                    when (SheetLayout.afterDrag(expandedState.value, total, DRAG_THRESHOLD.toPx())) {
                                        SheetDrag.EXPAND -> expanded = true
                                        SheetDrag.REDUCE -> expanded = false
                                        SheetDrag.CLOSE -> close.value()
                                        SheetDrag.NONE -> Unit
                                    }
                                },
                            ) { change, dy ->
                                change.consume()
                                total += dy
                            }
                        }
                        .semantics {
                            contentDescription = gripLabel
                            stateDescription = state
                        },
                ) {
                    Box(
                        modifier = Modifier
                            .size(width = 28.dp, height = 4.dp)
                            .clip(RoundedCornerShape(2.dp))
                            .background(EsquisseColors.StudioMutedLight),
                    )
                }
                Text(
                    title,
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 15.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.weight(1f).semantics { heading() },
                )
                if (!largeText()) headerAction()
                IconButton(onClick = onClose, modifier = Modifier.size(48.dp)) {
                    Icon(
                        Icons.Default.Close,
                        contentDescription = stringResource(R.string.sheet_close, title),
                        tint = EsquisseColors.StudioPaperDefault,
                    )
                }
            }
            if (largeText()) headerAction()
            CompositionLocalProvider(LocalPanelInSheet provides true, content = content)
        }
    }
}

private val DRAG_THRESHOLD = 24.dp
