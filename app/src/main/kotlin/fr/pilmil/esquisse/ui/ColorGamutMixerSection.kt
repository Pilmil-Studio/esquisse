package fr.pilmil.esquisse.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.color.ColorMath
import fr.pilmil.esquisse.color.GamutMaskPreset
import fr.pilmil.esquisse.color.GamutMaskSpec
import fr.pilmil.esquisse.color.SpectralMixer
import kotlin.math.roundToInt

private val ETAT_ART_SHAPE = RoundedCornerShape(4.dp)

/**
 * Sections repliables ajoutées à [ColorPopover] (état de l'art 2026) :
 * - Masque de gamme chromatique (Krita / James Gurney) ;
 * - Mélangeur pigmentaire spectral Kubelka-Munk 4 bandes (Rebelle / CSP / Krita).
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun GamutMaskSection(
    spec: GamutMaskSpec,
    onSpecChange: (GamutMaskSpec) -> Unit,
) {
    val haptic = LocalHapticFeedback.current
    val summary = if (!spec.isActive) {
        stringResource(R.string.gamut_mask_off)
    } else {
        val rot = ColorMath.normalizeHue(spec.rotationDeg).roundToInt()
        val lock = stringResource(if (spec.locked) R.string.gamut_mask_locked_short else R.string.gamut_mask_free_short)
        "${stringResource(gamutPresetLabel(spec.preset))} · ${rot}° · $lock"
    }

    HorizontalDivider(thickness = 1.dp, color = MaterialTheme.colorScheme.outlineVariant)
    CollapsibleSection(
        title = stringResource(R.string.gamut_mask_header),
        summary = summary,
        stateKey = "color-gamut-mask",
    ) {
        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            GamutMaskPreset.entries.forEach { preset ->
                PilmilToolChip(
                    label = stringResource(gamutPresetLabel(preset)),
                    selected = spec.preset == preset,
                ) {
                    haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                    onSpecChange(spec.copy(preset = preset))
                }
            }
        }
        if (spec.isActive) {
            val rotationLabel = stringResource(R.string.gamut_mask_rotation)
            val rotInt = ColorMath.normalizeHue(spec.rotationDeg).roundToInt()
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                PilmilToolChip(label = "−15°", selected = null) {
                    haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                    onSpecChange(spec.copy(rotationDeg = ColorMath.normalizeHue(spec.rotationDeg - 15f)))
                }
                Text(
                    text = "$rotInt°",
                    color = MaterialTheme.colorScheme.onSurface,
                    fontFamily = FontFamily.Monospace,
                    fontSize = 12.sp,
                    modifier = Modifier.weight(1f).semantics { contentDescription = "$rotationLabel $rotInt°" },
                )
                PilmilToolChip(label = "+15°", selected = null) {
                    haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                    onSpecChange(spec.copy(rotationDeg = ColorMath.normalizeHue(spec.rotationDeg + 15f)))
                }
            }
            Slider(
                value = ColorMath.normalizeHue(spec.rotationDeg),
                onValueChange = { onSpecChange(spec.copy(rotationDeg = it)) },
                valueRange = 0f..359f,
                colors = studioSliderColors(),
                modifier = Modifier.semantics {
                    contentDescription = rotationLabel
                    stateDescription = "$rotInt°"
                },
            )
            PilmilToolChip(
                label = stringResource(if (spec.locked) R.string.gamut_mask_locked else R.string.gamut_mask_lock),
                selected = spec.locked,
            ) {
                haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                onSpecChange(spec.copy(locked = !spec.locked))
            }
        }
    }
}

@Composable
internal fun SpectralMixerSection(
    activeColorArgb: Int,
    wells: List<Int>,
    leftWellIdx: Int,
    rightWellIdx: Int,
    ratio: Float,
    onSelectWell: (index: Int, loadActive: Boolean) -> Unit,
    onRatioChange: (Float) -> Unit,
    onPickMixed: (Int) -> Unit,
) {
    val haptic = LocalHapticFeedback.current
    val safeLeft = leftWellIdx.coerceIn(0, (wells.size - 1).coerceAtLeast(0))
    val safeRight = rightWellIdx.coerceIn(0, (wells.size - 1).coerceAtLeast(0))
    val colorA = wells.getOrElse(safeLeft) { 0xFF1B4F9C.toInt() }
    val colorB = wells.getOrElse(safeRight) { 0xFFF2D024.toInt() }
    val strip = SpectralMixer.mixStrip(colorA, colorB, SpectralMixer.DEFAULT_STRIP_STEPS)
    val mixed = SpectralMixer.mixPair(colorA, colorB, ratio)
    val ratioPct = (ratio.coerceIn(0f, 1f) * 100f).roundToInt()

    HorizontalDivider(thickness = 1.dp, color = MaterialTheme.colorScheme.outlineVariant)
    CollapsibleSection(
        title = stringResource(R.string.spectral_mixer_header),
        summary = "${colorHex(mixed)} · $ratioPct %",
        stateKey = "color-spectral-mixer",
    ) {
        Text(
            text = stringResource(R.string.spectral_mixer_wells).uppercase(),
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            fontFamily = FontFamily.Monospace,
            fontSize = 11.sp,
            letterSpacing = 0.08.em,
        )
        Row(
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalAlignment = Alignment.CenterVertically,
            modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
        ) {
            wells.forEachIndexed { idx, argb ->
                val isEndpoint = idx == safeLeft || idx == safeRight
                val slotDesc = stringResource(R.string.spectral_mixer_well_cd, idx + 1, colorHex(argb))
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .size(48.dp)
                        .clip(ETAT_ART_SHAPE)
                        .background(Color(argb))
                        .border(
                            width = if (isEndpoint) 2.dp else 1.dp,
                            color = if (isEndpoint) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outline,
                            shape = ETAT_ART_SHAPE,
                        )
                        .semantics {
                            contentDescription = slotDesc
                            selected = isEndpoint
                        }
                        .clickable(role = Role.Button) {
                            haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                            onSelectWell(idx, false)
                        },
                ) {
                    if (isEndpoint) {
                        val tag = if (idx == safeLeft) "A" else "B"
                        Text(
                            tag,
                            color = inkOn(argb),
                            fontFamily = FontFamily.Monospace,
                            fontSize = 11.sp,
                            fontWeight = FontWeight.Bold,
                        )
                    }
                }
            }
            PilmilToolChip(label = stringResource(R.string.spectral_mixer_load), selected = null) {
                haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                onSelectWell(safeLeft, true)
            }
        }
        Text(
            text = stringResource(R.string.spectral_mixer_strip).uppercase(),
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            fontFamily = FontFamily.Monospace,
            fontSize = 11.sp,
            letterSpacing = 0.08.em,
        )
        Row(
            horizontalArrangement = Arrangement.spacedBy(2.dp),
            modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
        ) {
            strip.forEach { argb ->
                val isCurrent = argb == activeColorArgb
                val swatchDesc = stringResource(R.string.color_hex, colorHex(argb))
                Box(
                    modifier = Modifier
                        .size(48.dp)
                        .clip(ETAT_ART_SHAPE)
                        .background(Color(argb))
                        .border(
                            width = if (isCurrent) 2.dp else 1.dp,
                            color = if (isCurrent) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outline,
                            shape = ETAT_ART_SHAPE,
                        )
                        .semantics {
                            contentDescription = swatchDesc
                            selected = isCurrent
                        }
                        .clickable(role = Role.Button) {
                            haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                            onPickMixed(argb)
                        },
                )
            }
        }
        val ratioLabel = stringResource(R.string.spectral_mixer_ratio)
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier.fillMaxWidth(),
        ) {
            PilmilToolChip(label = "−10%", selected = null) {
                haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                onRatioChange((ratio - 0.1f).coerceIn(0f, 1f))
            }
            Text(
                text = "$ratioPct %",
                color = MaterialTheme.colorScheme.onSurface,
                fontFamily = FontFamily.Monospace,
                fontSize = 12.sp,
                modifier = Modifier.weight(1f),
            )
            PilmilToolChip(label = "+10%", selected = null) {
                haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                onRatioChange((ratio + 0.1f).coerceIn(0f, 1f))
            }
        }
        Slider(
            value = ratio.coerceIn(0f, 1f),
            onValueChange = onRatioChange,
            valueRange = 0f..1f,
            colors = studioSliderColors(),
            modifier = Modifier.semantics {
                contentDescription = ratioLabel
                stateDescription = "$ratioPct %"
            },
        )
        PilmilToolChip(
            label = stringResource(R.string.spectral_mixer_apply, colorHex(mixed)),
            selected = null,
            modifier = Modifier.fillMaxWidth(),
        ) {
            haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
            onPickMixed(mixed)
        }
    }
}

@Composable
internal fun PilmilToolChip(
    label: String,
    selected: Boolean?,
    modifier: Modifier = Modifier,
    onClick: () -> Unit,
) {
    val isSelected = selected == true
    Box(
        contentAlignment = Alignment.Center,
        modifier = modifier
            .heightIn(min = 48.dp)
            .clip(ETAT_ART_SHAPE)
            .background(if (isSelected) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceVariant)
            .border(
                width = 1.dp,
                color = if (isSelected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outline,
                shape = ETAT_ART_SHAPE,
            )
            .then(if (selected != null) Modifier.semantics { this.selected = isSelected } else Modifier)
            .clickable(role = Role.Button, onClick = onClick)
            .padding(horizontal = 10.dp, vertical = 6.dp),
    ) {
        Text(
            text = label,
            color = if (isSelected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface,
            fontSize = 12.sp,
            fontWeight = if (isSelected) FontWeight.SemiBold else FontWeight.Normal,
        )
    }
}

private fun gamutPresetLabel(preset: GamutMaskPreset): Int = when (preset) {
    GamutMaskPreset.NONE -> R.string.gamut_preset_none
    GamutMaskPreset.ATMOSPHERIC_TRIAD -> R.string.gamut_preset_triad
    GamutMaskPreset.COMPLEMENTARY_BAND -> R.string.gamut_preset_band
    GamutMaskPreset.Y_SPLIT -> R.string.gamut_preset_ysplit
    GamutMaskPreset.MOOD_DIAMOND -> R.string.gamut_preset_diamond
}
