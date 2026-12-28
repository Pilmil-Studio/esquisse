package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.material3.Slider
import androidx.compose.runtime.Composable
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import fr.pilmil.esquisse.R

/** Réglage Règle, Ellipse, Parallèles et lignes de Vitesse de l'onglet Toile. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun ShapeGuideSection(guide: ShapeGuideState, onChange: (ShapeGuideState) -> Unit) {
    SectionTitle(stringResource(R.string.shape_guide_section))
    val types = listOf(
        R.string.persp_off,
        R.string.shape_guide_ruler,
        R.string.shape_guide_ellipse,
        R.string.shape_guide_parallel,
        R.string.shape_guide_speed,
    )
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        types.forEachIndexed { type, label ->
            AtelierChoiceChip(stringResource(label), guide.type == type, corner = 4.dp) { onChange(guide.copy(type = type)) }
        }
    }
    if (guide.type == 0) return
    SwitchRow(stringResource(R.string.persp_snap), guide.snap) { onChange(guide.copy(snap = it)) }
    if (guide.type == 4) return
    SectionTitle(stringResource(R.string.shape_guide_angle, GuideGeometry.displayDegrees(guide.angleDeg)))
    Slider(
        value = GuideGeometry.halfTurn(guide.angleDeg),
        onValueChange = { onChange(guide.copy(angleDeg = it)) },
        valueRange = -90f..90f,
        colors = studioSliderColors(),
    )
    if (guide.type != 2) return
    SectionTitle(stringResource(R.string.shape_guide_rx, guide.rx.toInt()))
    Slider(
        value = guide.rx,
        onValueChange = { onChange(guide.copy(rx = it)) },
        valueRange = 40f..800f,
        colors = studioSliderColors(),
    )
    SectionTitle(stringResource(R.string.shape_guide_ry, guide.ry.toInt()))
    Slider(
        value = guide.ry,
        onValueChange = { onChange(guide.copy(ry = it)) },
        valueRange = 40f..800f,
        colors = studioSliderColors(),
    )
}
