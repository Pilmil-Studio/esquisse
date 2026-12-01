package fr.pilmil.esquisse.ui

import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.SwitchDefaults
import androidx.compose.runtime.Composable

/** Couleurs des curseurs de l'atelier : sans elles, Material complète avec ses teintes mauves par défaut. */
@Composable
internal fun studioSliderColors() = SliderDefaults.colors(
    thumbColor = EsquisseColors.StudioAccent,
    activeTrackColor = EsquisseColors.StudioAccent,
    activeTickColor = EsquisseColors.StudioFloatingElevated,
    inactiveTrackColor = EsquisseColors.StudioBorder,
    inactiveTickColor = EsquisseColors.StudioMutedLight,
)

@Composable
internal fun studioSwitchColors() = SwitchDefaults.colors(
    checkedThumbColor = EsquisseColors.StationeryInk,
    checkedTrackColor = EsquisseColors.StudioAccent,
    uncheckedThumbColor = EsquisseColors.StudioMutedLight,
    uncheckedTrackColor = EsquisseColors.StudioFloatingElevated,
    uncheckedBorderColor = EsquisseColors.StudioMutedLight,
)
