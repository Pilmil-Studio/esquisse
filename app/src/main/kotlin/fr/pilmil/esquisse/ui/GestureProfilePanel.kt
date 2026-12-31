package fr.pilmil.esquisse.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.prefs.DrawingDraft
import fr.pilmil.esquisse.prefs.DrawingSettings
import fr.pilmil.esquisse.prefs.GestureProfiles
import kotlin.math.PI
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * Tracé synthétique fixe de l'aperçu « Dessin » : une vague à pression variable, avec un léger tremblement.
 * Illustration seulement (lissage par moyenne glissante, courbe de pression appliquée à l'épaisseur) : ce n'est
 * pas le moteur et rien n'est écrit dans le document.
 */
internal object GestureStrokePreview {
    /** Position et épaisseur relatives (0 à 1, l'épaisseur étant une fraction de la hauteur). */
    data class Point(val x: Float, val y: Float, val width: Float)

    const val SAMPLES = 64
    private const val MIN_WIDTH = 0.02f
    private const val MAX_WIDTH = 0.12f
    private const val MAX_SMOOTH_RADIUS = 10

    internal fun rawY(t: Float): Float =
        0.5f + 0.28f * sin(2.0 * PI * 1.5 * t).toFloat() + 0.03f * sin(2.0 * PI * 17.0 * t).toFloat()

    internal fun pressureAt(t: Float): Float =
        0.1f + 0.9f * (0.5f + 0.5f * sin(2.0 * PI * 2.0 * t - PI / 2).toFloat())

    fun build(settings: DrawingSettings): List<Point> {
        val ts = List(SAMPLES) { it / (SAMPLES - 1).toFloat() }
        val ys = ts.map(::rawY)
        val radius = (settings.stabilizationPct.coerceIn(0f, 100f) / 100f * MAX_SMOOTH_RADIUS).roundToInt()
        return ts.mapIndexed { i, t ->
            val lo = maxOf(0, i - radius)
            val hi = minOf(SAMPLES - 1, i + radius)
            val y = (lo..hi).sumOf { ys[it].toDouble() }.toFloat() / (hi - lo + 1)
            val w = MIN_WIDTH + (MAX_WIDTH - MIN_WIDTH) * settings.pressureCurve.apply(pressureAt(t))
            Point(t, y, w)
        }
    }
}

private enum class NameDialog { NEW, RENAME }

/**
 * Rubrique « Dessin » : profils nommés (doigt / stylet), brouillon local de lissage et de courbe de pression,
 * aperçu sur tracé synthétique. Rien n'est écrit avant « Adopter » ; le changement vaut pour le trait suivant.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun GestureProfilePanel(
    profiles: GestureProfiles,
    pressureAvailable: Boolean,
    onProfilesChange: (GestureProfiles) -> Unit,
) {
    var editingId by rememberSaveable { mutableStateOf(profiles.activeForFinger) }
    val editing = profiles.byId(editingId) ?: profiles.profiles.first()
    var draft by remember(editing.id, editing.settings) { mutableStateOf(DrawingDraft(editing.settings)) }
    var dialog by remember { mutableStateOf<NameDialog?>(null) }
    var calibrating by rememberSaveable { mutableStateOf(false) }

    Text(stringResource(R.string.ux_f_profiles_desc), color = EsquisseColors.StudioMutedLight, fontSize = 12.sp)
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        profiles.profiles.forEach { p ->
            AtelierChoiceChip(p.name, p.id == editing.id) { editingId = p.id }
        }
        AtelierChip(stringResource(R.string.ux_f_profile_new), false) { dialog = NameDialog.NEW }
    }
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        AtelierChoiceChip(stringResource(R.string.ux_f_use_finger), profiles.activeForFinger == editing.id) {
            onProfilesChange(profiles.selected(false, editing.id))
        }
        AtelierChoiceChip(stringResource(R.string.ux_f_use_stylus), profiles.activeForStylus == editing.id) {
            onProfilesChange(profiles.selected(true, editing.id))
        }
        AtelierChip(stringResource(R.string.ux_f_profile_rename), false) { dialog = NameDialog.RENAME }
        if (profiles.canDelete) {
            AtelierChip(stringResource(R.string.ux_f_profile_delete), false) {
                onProfilesChange(profiles.deleted(editing.id))
            }
        }
    }
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        AtelierChip(stringResource(R.string.calib_start), false) { calibrating = true }
        if (editing.calibration != null) {
            AtelierChip(stringResource(R.string.calib_restore), false) { onProfilesChange(profiles.restored(editing.id)) }
        }
    }
    if (calibrating) {
        CalibrationDialog(profiles, onProfilesChange) { calibrating = false }
    }
    if (!profiles.canDelete) {
        Text(stringResource(R.string.ux_f_cannot_delete_last), color = EsquisseColors.StudioMutedLight, fontSize = 12.sp)
    }

    val sliderColors = studioSliderColors()
    val smoothingLabel = stringResource(R.string.settings_stabilization)
    val shown = draft.shown
    Row(horizontalArrangement = Arrangement.SpaceBetween, modifier = Modifier.fillMaxWidth()) {
        Text(stringResource(R.string.settings_stabilization), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
        Text(
            stringResource(R.string.settings_stabilization_fmt, draft.draft.stabilizationPct.roundToInt()),
            color = EsquisseColors.StudioAccent,
            fontSize = 12.sp,
        )
    }
    Slider(
        value = draft.draft.stabilizationPct,
        onValueChange = { draft = draft.editStabilization(it.roundToInt().toFloat()) },
        valueRange = 0f..100f,
        colors = sliderColors,
        modifier = Modifier.semantics { contentDescription = smoothingLabel },
    )
    Text(stringResource(R.string.settings_stabilization_desc), color = EsquisseColors.StudioMutedLight, fontSize = 12.sp)

    if (pressureAvailable) {
        Text(stringResource(R.string.pressure_curve_desc), color = EsquisseColors.StudioMutedLight, fontSize = 12.sp)
        PressureCurveEditor(curve = draft.draft.pressureCurve, onCurveChange = { draft = draft.editCurve(it) })
    } else {
        Text(stringResource(R.string.ux_f_no_pressure), color = EsquisseColors.StudioMutedLight, fontSize = 12.sp)
    }

    Text(
        stringResource(if (draft.comparing) R.string.ux_f_preview_adopted else R.string.ux_f_preview_draft),
        color = EsquisseColors.StudioMutedLight,
        fontSize = 12.sp,
    )
    StrokePreview(shown)
    if (draft.isDirty) {
        FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            AtelierChip(stringResource(R.string.ux_f_compare), draft.comparing) { draft = draft.toggleCompare() }
            AtelierChip(stringResource(R.string.action_cancel), false) { draft = draft.cancel() }
            AtelierChip(stringResource(R.string.ux_f_adopt), false) {
                draft = draft.adopt { onProfilesChange(profiles.withSettings(editing.id, it)) }
            }
        }
    }

    dialog?.let { kind ->
        var name by remember(kind) { mutableStateOf(if (kind == NameDialog.RENAME) editing.name else "") }
        AlertDialog(
            onDismissRequest = { dialog = null },
            title = {
                Text(stringResource(if (kind == NameDialog.NEW) R.string.ux_f_profile_new else R.string.ux_f_profile_rename))
            },
            text = {
                OutlinedTextField(
                    value = name,
                    onValueChange = { name = it },
                    label = { Text(stringResource(R.string.ux_f_profile_name)) },
                    singleLine = true,
                )
            },
            confirmButton = {
                TextButton(
                    onClick = {
                        if (kind == NameDialog.NEW) {
                            val next = profiles.created(name, editing.id)
                            onProfilesChange(next)
                            editingId = next.profiles.last().id
                        } else {
                            onProfilesChange(profiles.renamed(editing.id, name))
                        }
                        dialog = null
                    },
                ) { Text(stringResource(R.string.action_save)) }
            },
            dismissButton = { TextButton(onClick = { dialog = null }) { Text(stringResource(R.string.action_cancel)) } },
        )
    }
}

@Composable
private fun StrokePreview(settings: DrawingSettings) {
    val points = remember(settings) { GestureStrokePreview.build(settings) }
    val color = EsquisseColors.StudioPaperDefault
    val description = stringResource(R.string.ux_f_preview_desc)
    Canvas(
        modifier = Modifier
            .fillMaxWidth()
            .height(96.dp)
            .semantics { contentDescription = description },
    ) {
        val pad = size.height * 0.1f
        val w = size.width - 2 * pad
        val h = size.height - 2 * pad
        points.zipWithNext().forEach { (a, b) ->
            drawLine(
                color = color,
                start = Offset(pad + a.x * w, pad + a.y * h),
                end = Offset(pad + b.x * w, pad + b.y * h),
                strokeWidth = (a.width + b.width) / 2f * size.height,
                cap = StrokeCap.Round,
            )
        }
    }
}
