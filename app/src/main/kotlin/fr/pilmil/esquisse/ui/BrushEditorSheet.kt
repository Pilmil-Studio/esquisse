package fr.pilmil.esquisse.ui

import androidx.compose.material.icons.Icons
import androidx.compose.ui.semantics.heading
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.wrapContentHeight
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.brush.BrushDynamicsProfile
import fr.pilmil.esquisse.engine.BrushDynamics
import fr.pilmil.esquisse.prefs.BrushAdjustment
import fr.pilmil.esquisse.prefs.BrushEdgeStyle
import fr.pilmil.esquisse.prefs.BrushTipShape
import fr.pilmil.esquisse.prefs.CustomBrushStore
import kotlin.math.abs
import kotlin.math.roundToInt

/**
 * Feuille compacte « Régler / Créer la brosse » (4 curseurs principaux + studio de dynamique avancé).
 *
 * Paramètres supportés par le moteur en surcharge (`es_brush_overrides`) :
 * grain, dureté, sensibilité à la vitesse, style d'extrémité, forme d'embout (`Circle`/`Flat`/`Square`/`Dry`),
 * aplatissement (`fixed_aspect`), réaction à l'inclinaison (`tilt_response`), dispersion (`scatter`) et reprise humide.
 * Paramètres moteur encore liés au preset C++ uniquement (suivi ultérieur) :
 * `spacingRatio`, `angleJitter`, `dwellBoost`, plages `min/maxRadiusFactor` et `min/maxOpacityFactor`,
 * `fixedAngle`, `grainAnchor` et courbe de pression par brosse.
 */
@Composable
fun BrushEditorDialog(
    base: BrushDescriptor,
    initialAdjustment: BrushAdjustment,
    /** Faux pour le réglage d'une brosse essentielle, qui n'a ni nom à saisir ni dynamique étendue. */
    isCreateOrRename: Boolean,
    initialName: String,
    previewColorArgb: Int,
    onDismiss: () -> Unit,
    onConfirm: (name: String, adjustment: BrushAdjustment) -> Unit,
    /** Brosse livrée qui sert de modèle : l'enregistrement en crée une copie personnelle. */
    copyOf: String? = null,
) {
    val fallbackName = stringResource(R.string.brush_default_name)
    var name by remember { mutableStateOf(initialName) }
    var useEditedAdjustment by remember { mutableStateOf(true) }
    var grain by remember { mutableFloatStateOf(initialAdjustment.grain ?: base.defaultGrain) }
    var hardness by remember { mutableFloatStateOf(initialAdjustment.hardness ?: base.defaultHardness) }
    var speedSensitivity by remember {
        mutableFloatStateOf(initialAdjustment.speedSensitivity ?: base.defaultSpeedSensitivity)
    }
    var edgeStyle by remember { mutableStateOf(initialAdjustment.edgeStyle ?: base.defaultEdgeStyle) }
    var scatter by remember { mutableFloatStateOf(initialAdjustment.scatter ?: base.defaultScatter) }
    var tiltResponse by remember {
        mutableFloatStateOf(initialAdjustment.tiltResponse ?: base.defaultTiltResponse)
    }
    var fixedAspect by remember {
        mutableFloatStateOf(initialAdjustment.fixedAspect ?: base.defaultFixedAspect)
    }
    var wetPickup by remember { mutableFloatStateOf(initialAdjustment.wetPickup ?: 0f) }
    var tipShape by remember { mutableStateOf(initialAdjustment.tipShape) }
    var dynamics by remember { mutableStateOf(initialAdjustment.dynamics ?: BrushDynamics.NEUTRAL) }
    var showAdvanced by remember {
        mutableStateOf(
            initialAdjustment.scatter != null ||
                initialAdjustment.tiltResponse != null ||
                initialAdjustment.fixedAspect != null || initialAdjustment.tipShape != null || initialAdjustment.wetPickup != null ||
                initialAdjustment.dynamics != null,
        )
    }

    val currentAdjustment = BrushAdjustment(
        grain = if (abs(grain - base.defaultGrain) < 0.01f) null else grain.coerceIn(0f, 1f),
        hardness = if (abs(hardness - base.defaultHardness) < 0.01f) null else hardness.coerceIn(0f, 1f),
        speedSensitivity = if (abs(speedSensitivity - base.defaultSpeedSensitivity) < 0.02f) {
            null
        } else {
            speedSensitivity.coerceIn(0.05f, 3.0f)
        },
        edgeStyle = if (edgeStyle == base.defaultEdgeStyle) null else edgeStyle,
        scatter = if (abs(scatter - base.defaultScatter) < 0.02f) null else scatter.coerceIn(0f, 4.0f),
        tiltResponse = if (abs(tiltResponse - base.defaultTiltResponse) < 0.01f) {
            null
        } else {
            tiltResponse.coerceIn(0f, 1f)
        },
        fixedAspect = if (abs(fixedAspect - base.defaultFixedAspect) < 0.01f) {
            null
        } else {
            fixedAspect.coerceIn(0.05f, 1.0f)
        },
        tipShape = tipShape,
        wetPickup = wetPickup.takeIf { it > 0f },
        dynamics = dynamics.takeUnless { it.isNeutral },
    )

    val rawColor = Color(previewColorArgb)
    val strokeColor = if (rawColor.luminance() < 0.16f) EsquisseColors.StudioPaperDefault else rawColor

    Dialog(onDismissRequest = onDismiss) {
        Surface(
            color = EsquisseColors.StudioFloatingBg,
            shape = RoundedCornerShape(20.dp),
            tonalElevation = 8.dp,
            modifier = Modifier
                .widthIn(max = 420.dp)
                .fillMaxWidth()
                .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(20.dp)),
        ) {
            Column(
                verticalArrangement = Arrangement.spacedBy(10.dp),
                modifier = Modifier
                    .verticalScroll(rememberScrollState())
                    .padding(18.dp),
            ) {
                Text(
                    text = stringResource(
                        if (isCreateOrRename) R.string.brush_editor_title_new else R.string.brush_editor_title_adjust,
                    ),
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 17.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.semantics { heading() },
                )
                if (copyOf != null) {
                    Text(
                        stringResource(R.string.brush_editor_copy_note, copyOf),
                        color = EsquisseColors.StudioMutedLight,
                        fontSize = 12.sp,
                    )
                }

                if (isCreateOrRename) {
                    OutlinedTextField(
                        value = name,
                        onValueChange = { if (it.length <= CustomBrushStore.MAX_NAME_LENGTH) name = it },
                        label = { Text(stringResource(R.string.brush_editor_name)) },
                        singleLine = true,
                        modifier = Modifier.fillMaxWidth(),
                    )
                }

                Row(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier.fillMaxWidth().selectableGroup(),
                ) {
                    BrushComparisonOption(
                        label = stringResource(R.string.brush_comparison_initial),
                        selected = !useEditedAdjustment,
                        modifier = Modifier.weight(1f),
                        onSelect = { useEditedAdjustment = false },
                    ) { drawEffectiveBrushPreview(base, initialAdjustment, strokeColor) }
                    BrushComparisonOption(
                        label = stringResource(R.string.brush_comparison_edited),
                        selected = useEditedAdjustment,
                        modifier = Modifier.weight(1f),
                        onSelect = { useEditedAdjustment = true },
                    ) { drawEffectiveBrushPreview(base, currentAdjustment, strokeColor) }
                }
                // Aperçu de trait en direct (rendu moteur C++ suréchantillonné avec debounce)
                Surface(
                    color = Color(0xFF1E1E22),
                    shape = RoundedCornerShape(4.dp),
                    modifier = Modifier
                        .fillMaxWidth()
                        .height(60.dp),
                ) {
                    BrushStrokePreview(
                        base = base,
                        adjustment = currentAdjustment,
                        color = strokeColor,
                        debounceMs = 45L,
                        modifier = Modifier
                            .fillMaxWidth()
                            .height(60.dp)
                            .padding(horizontal = 12.dp, vertical = 6.dp),
                    )
                }

                BrushDynamicsSummary(BrushDynamicsProfile.of(currentAdjustment, base))

                LabeledBrushSlider(
                    label = stringResource(R.string.brush_editor_grain),
                    valueText = "${(grain * 100f).roundToInt()} %",
                    value = grain,
                    range = 0f..1f,
                    onValueChange = { grain = it },
                )

                LabeledBrushSlider(
                    label = stringResource(R.string.brush_editor_hardness),
                    valueText = "${(hardness * 100f).roundToInt()} %",
                    value = hardness,
                    range = 0f..1f,
                    onValueChange = { hardness = it },
                )

                // Réaction à la vitesse : 0..100 % mappé sur 0.1..1.5 px/ms
                val speedPct = ((speedSensitivity - 0.1f) / 1.4f).coerceIn(0f, 1f)
                LabeledBrushSlider(
                    label = stringResource(R.string.brush_editor_speed),
                    valueText = "${(speedPct * 100f).roundToInt()} %",
                    value = speedPct,
                    range = 0f..1f,
                    onValueChange = { speedSensitivity = 0.1f + it * 1.4f },
                )

                Text(
                    text = stringResource(R.string.brush_editor_taper),
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 13.sp,
                )
                Row(
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    listOf(
                        BrushEdgeStyle.ROUND to R.string.brush_taper_none,
                        BrushEdgeStyle.SOFT to R.string.brush_taper_soft,
                        BrushEdgeStyle.TAPERED to R.string.brush_taper_tapered,
                    ).forEach { (style, labelRes) ->
                        val selected = edgeStyle == style
                        Surface(
                            color = if (selected) EsquisseColors.StudioSelectedBg else Color(0x18FFFFFF),
                            shape = RoundedCornerShape(10.dp),
                            modifier = Modifier
                                .weight(1f)
                                .clip(RoundedCornerShape(10.dp))
                                .border(
                                    width = if (selected) 1.dp else 0.dp,
                                    color = if (selected) EsquisseColors.StudioAccent else Color.Transparent,
                                    shape = RoundedCornerShape(10.dp),
                                )
                                .selectable(selected, role = Role.RadioButton) { edgeStyle = style },
                        ) {
                            Text(
                                text = stringResource(labelRes),
                                color = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
                                fontSize = 12.sp,
                                fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
                                modifier = Modifier
                                    .heightIn(min = 48.dp)
                                    .wrapContentHeight(Alignment.CenterVertically)
                                    .padding(horizontal = 8.dp, vertical = 8.dp),
                            )
                        }
                    }
                }

                // Tiroir avancé pour utilisateurs exigeants
                val advancedState = stringResource(
                    if (showAdvanced) R.string.section_state_open else R.string.section_state_closed,
                )
                TextButton(
                    onClick = { showAdvanced = !showAdvanced },
                    modifier = Modifier.align(Alignment.Start).semantics { stateDescription = advancedState },
                ) {
                    Icon(
                        if (showAdvanced) Icons.Default.ExpandLess else Icons.Default.ExpandMore,
                        contentDescription = null,
                        tint = EsquisseColors.StudioAccent,
                    )
                    Text(
                        text = stringResource(R.string.brush_editor_advanced),
                        color = EsquisseColors.StudioAccent,
                        fontSize = 13.sp,
                    )
                }

                AnimatedVisibility(visible = showAdvanced) {
                    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                        Text(
                            stringResource(R.string.brush_studio_tip_section),
                            color = EsquisseColors.StudioAccent,
                            fontSize = 12.sp,
                            fontWeight = FontWeight.SemiBold,
                        )
                        Text(
                            stringResource(R.string.brush_editor_tip),
                            color = EsquisseColors.StudioPaperDefault,
                            fontSize = 13.sp,
                        )
                        listOf(
                            listOf(null to R.string.brush_tip_default, BrushTipShape.CIRCLE to R.string.brush_tip_circle, BrushTipShape.DRY to R.string.brush_editor_dry_tip),
                            listOf(BrushTipShape.FLAT to R.string.brush_tip_flat, BrushTipShape.SQUARE to R.string.brush_tip_square),
                        ).forEach { choices ->
                            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                                choices.forEach { (tip, label) ->
                                    FilterChip(
                                        selected = tipShape == tip,
                                        onClick = { tipShape = tip },
                                        label = { Text(stringResource(label)) },
                                        colors = studioFilterChipColors(),
                                        modifier = Modifier.weight(1f).heightIn(min = 48.dp),
                                    )
                                }
                            }
                        }
                        LabeledBrushSlider(
                            label = stringResource(R.string.brush_editor_aspect),
                            valueText = "${(fixedAspect * 100f).roundToInt()} %",
                            value = fixedAspect,
                            range = 0.15f..1.0f,
                            onValueChange = { fixedAspect = it },
                        )

                        Text(
                            stringResource(R.string.brush_studio_dynamics_section),
                            color = EsquisseColors.StudioAccent,
                            fontSize = 12.sp,
                            fontWeight = FontWeight.SemiBold,
                            modifier = Modifier.padding(top = 4.dp),
                        )
                        LabeledBrushSlider(
                            label = stringResource(R.string.brush_editor_tilt),
                            valueText = "${(tiltResponse * 100f).roundToInt()} %",
                            value = tiltResponse,
                            range = 0f..1f,
                            onValueChange = { tiltResponse = it },
                        )
                        LabeledBrushSlider(
                            label = stringResource(R.string.brush_editor_scatter),
                            valueText = "${((scatter / 3.0f) * 100f).roundToInt()} %",
                            value = scatter,
                            range = 0f..3.0f,
                            onValueChange = { scatter = it },
                        )
                        LabeledBrushSlider(
                            label = stringResource(R.string.brush_editor_wet_pickup),
                            valueText = "${(wetPickup * 100f).roundToInt()} %",
                            value = wetPickup,
                            range = 0f..1f,
                            onValueChange = { wetPickup = it },
                        )
                        // Les réglages des brosses d'origine sont enregistrés sans dynamique : réservée aux brosses personnelles.
                        if (isCreateOrRename) BrushDynamicsSection(dynamics) { dynamics = it }
                    }
                }

                Row(
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    TextButton(
                        onClick = {
                            grain = base.defaultGrain
                            hardness = base.defaultHardness
                            speedSensitivity = base.defaultSpeedSensitivity
                            edgeStyle = base.defaultEdgeStyle
                            scatter = base.defaultScatter
                            tiltResponse = base.defaultTiltResponse
                            fixedAspect = base.defaultFixedAspect
                            tipShape = null
                            wetPickup = 0f
                            dynamics = BrushDynamics.NEUTRAL.copy(bitmapTipId = dynamics.bitmapTipId)
                        },
                    ) {
                        Text(
                            text = stringResource(R.string.brush_editor_reset),
                            color = EsquisseColors.StudioMutedLight,
                            fontSize = 12.sp,
                        )
                    }

                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        TextButton(onClick = onDismiss) {
                            Text(stringResource(R.string.action_cancel))
                        }
                        Button(
                            onClick = {
                                val finalName = name.trim().ifEmpty { fallbackName }
                                onConfirm(finalName, if (useEditedAdjustment) currentAdjustment else initialAdjustment)
                            },
                            colors = ButtonDefaults.buttonColors(
                                containerColor = EsquisseColors.StudioAccent,
                                contentColor = Color(0xFF1A1A1D),
                            ),
                        ) {
                            Text(stringResource(R.string.brush_editor_save))
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun BrushComparisonOption(
    label: String,
    selected: Boolean,
    modifier: Modifier,
    onSelect: () -> Unit,
    preview: DrawScope.() -> Unit,
) {
    val shape = RoundedCornerShape(4.dp)
    Column(
        modifier = modifier
            .clip(shape)
            .border(1.dp, if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioBorder, shape)
            .selectable(selected, role = Role.RadioButton, onClick = onSelect)
            .padding(8.dp),
    ) {
        Text(label, color = EsquisseColors.StudioPaperDefault)
        Canvas(Modifier.fillMaxWidth().height(36.dp), onDraw = preview)
    }
}

@Composable
internal fun LabeledBrushSlider(
    label: String,
    valueText: String,
    value: Float,
    range: ClosedFloatingPointRange<Float>,
    onValueChange: (Float) -> Unit,
) {
    Column {
        Row(
            horizontalArrangement = Arrangement.SpaceBetween,
            modifier = Modifier.fillMaxWidth(),
        ) {
            Text(
                text = label,
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 13.sp,
            )
            Text(
                text = valueText,
                color = EsquisseColors.StudioMutedLight,
                fontSize = 12.sp,
            )
        }
        Spacer(modifier = Modifier.height(2.dp))
        Slider(
            value = value.coerceIn(range.start, range.endInclusive),
            onValueChange = onValueChange,
            valueRange = range,
            colors = studioSliderColors(),
            modifier = Modifier.semantics {
                contentDescription = label
                stateDescription = valueText
            },
        )
    }
}
