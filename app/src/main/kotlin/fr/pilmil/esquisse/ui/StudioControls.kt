package fr.pilmil.esquisse.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R

/** Vrai dans la feuille basse du téléphone : le panneau en prend la largeur et la hauteur au lieu des siennes. */
internal val LocalPanelInSheet = staticCompositionLocalOf { false }

/** Largeur et contour d'un panneau flottant ; dans la feuille basse, toute la largeur et pas de second contour. */
@Composable
internal fun Modifier.studioPanel(width: Dp, shape: Shape): Modifier =
    if (LocalPanelInSheet.current) {
        fillMaxWidth()
    } else {
        width(width).border(1.dp, EsquisseColors.StudioBorder, shape)
    }

@Composable
internal fun Modifier.studioPanelHeight(max: Dp): Modifier =
    if (LocalPanelInSheet.current) this else heightIn(max = max)

/** Grands caractères : les rangées de libellés passent en défilement ou sur une colonne plutôt que d'être tronquées. */
@Composable
internal fun largeText(): Boolean = LocalDensity.current.fontScale > 1.3f

/** Couleurs des curseurs de l'atelier : sans elles, Material complète avec ses teintes mauves par défaut. */
@Composable
internal fun studioSliderColors() = SliderDefaults.colors(
    thumbColor = EsquisseColors.StudioAccent,
    activeTrackColor = EsquisseColors.StudioAccent,
    activeTickColor = EsquisseColors.StudioFloatingElevated,
    inactiveTrackColor = EsquisseColors.StudioOutline,
    inactiveTickColor = EsquisseColors.StudioInk,
)

@Composable
internal fun studioSwitchColors() = SwitchDefaults.colors(
    checkedThumbColor = EsquisseColors.StationeryInk,
    checkedTrackColor = EsquisseColors.StudioAccent,
    uncheckedThumbColor = EsquisseColors.StudioMutedLight,
    uncheckedTrackColor = EsquisseColors.StudioFloatingElevated,
    uncheckedBorderColor = EsquisseColors.StudioMutedLight,
)

@Composable
internal fun studioFilterChipColors() = FilterChipDefaults.filterChipColors(
    containerColor = EsquisseColors.StudioFloatingElevated,
    labelColor = EsquisseColors.StudioPaperDefault,
    selectedContainerColor = EsquisseStudioDarkColorScheme.secondaryContainer,
    selectedLabelColor = EsquisseColors.StudioAccent,
)

/**
 * Section repliée au départ : l'en-tête garde visible l'essentiel des réglages ([summary]) et retient son état
 * ([stateKey]) après une rotation.
 */
@Composable
internal fun CollapsibleSection(
    title: String,
    summary: String,
    stateKey: String,
    modifier: Modifier = Modifier,
    content: @Composable () -> Unit,
) {
    var open by rememberSaveable(key = "section-$stateKey") { mutableStateOf(false) }
    val state = stringResource(if (open) R.string.section_state_open else R.string.section_state_closed)
    val toggleLabel = stringResource(if (open) R.string.action_collapse else R.string.action_expand)
    val colors = MaterialTheme.colorScheme
    Column(modifier = modifier.fillMaxWidth()) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(min = 52.dp)
                .background(if (open) colors.surfaceVariant else colors.surface)
                .clickable(role = Role.Button, onClickLabel = toggleLabel) { open = !open }
                .semantics {
                    heading()
                    stateDescription = state
                }
                .padding(horizontal = 8.dp, vertical = 8.dp),
        ) {
            Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(
                    title.uppercase(),
                    color = if (open) colors.primary else colors.onSurface,
                    fontFamily = FontFamily.Monospace,
                    fontSize = 11.sp,
                    letterSpacing = 0.08.em,
                    fontWeight = FontWeight.SemiBold,
                )
                Text(
                    summary,
                    color = colors.onSurfaceVariant,
                    fontFamily = FontFamily.Monospace,
                    fontSize = 11.sp,
                )
            }
            Icon(
                if (open) Icons.Default.ExpandLess else Icons.Default.ExpandMore,
                contentDescription = null,
                tint = colors.onSurfaceVariant,
                modifier = Modifier.size(22.dp),
            )
        }
        if (open) {
            Column(
                verticalArrangement = Arrangement.spacedBy(6.dp),
                modifier = Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 8.dp),
            ) {
                content()
            }
        }
        HorizontalDivider(thickness = 1.dp, color = colors.outlineVariant)
    }
}
