package fr.pilmil.esquisse.ui

import androidx.compose.material3.ColorScheme
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.LocalTextStyle
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.em

/**
 * Palette des deux ambiances décrites dans `specs/design-system.md`.
 */
object EsquisseColors {
    // A. Galerie & Onboarding — « Papeterie calme »
    val StationeryBg = Color(0xFFF7F4EE)
    val StationerySurface = Color(0xFFECEAE4)
    val StationeryCard = Color(0xFFFCFBF8)
    val StationeryBorder = Color(0xFFD9D4C8)
    val StationeryInk = Color(0xFF1E1E20)
    val StationeryMuted = Color(0xFF5C5A55)
    val StationeryAccent = Color(0xFFC78A28)

    /** Accent assombri pour un texte, une icône ou un contour porteur de sens : [StationeryAccent] reste décoratif. */
    val StationeryAccentInk = Color(0xFF855812)
    val StationeryDanger = Color(0xFFB3261E)

    // B. Toile & Atelier — « Studio neutre »
    val StudioWorkspaceBg = Color(0xFF262628)
    val StudioFloatingBg = Color(0xE01E1E20)
    val StudioFloatingElevated = Color(0xFF2B2B2F)
    val StudioBorder = Color(0xFF3F3F44)
    val StudioPaperDefault = Color(0xFFF7F4EE)
    val StudioMutedLight = Color(0xFFB3AFA8)
    val StudioAccent = Color(0xFFFFD580)
    val StudioInk = Color(0xFF1E1E20)
    val StudioDanger = Color(0xFFF29A96)

    /** Contour qui porte un état ou délimite un champ ; [StudioBorder] ne fait que séparer. */
    val StudioOutline = Color(0xFF8F8F97)

    /** Icône d'un élément visible mais masqué par son parent. */
    val StudioDimmed = Color(0xFF8C8983)

    /** Fond d'un choix retenu, posé sur une surface du studio. */
    val StudioSelectedBg = Color(0x33FFD580)
}

/** Tous les rôles sont fixés : un rôle oublié reprendrait les teintes mauves de Material. */
val EsquisseStudioDarkColorScheme: ColorScheme = darkColorScheme(
    primary = EsquisseColors.StudioAccent,
    onPrimary = EsquisseColors.StudioInk,
    primaryContainer = Color(0xFF55492F),
    onPrimaryContainer = EsquisseColors.StudioAccent,
    inversePrimary = EsquisseColors.StationeryAccentInk,
    secondary = EsquisseColors.StudioAccent,
    onSecondary = EsquisseColors.StudioInk,
    secondaryContainer = Color(0xFF55492F),
    onSecondaryContainer = EsquisseColors.StudioAccent,
    tertiary = EsquisseColors.StudioMutedLight,
    onTertiary = EsquisseColors.StudioInk,
    tertiaryContainer = EsquisseColors.StudioBorder,
    onTertiaryContainer = EsquisseColors.StudioPaperDefault,
    background = EsquisseColors.StudioWorkspaceBg,
    onBackground = EsquisseColors.StudioPaperDefault,
    surface = EsquisseColors.StudioInk,
    onSurface = EsquisseColors.StudioPaperDefault,
    surfaceVariant = EsquisseColors.StudioFloatingElevated,
    onSurfaceVariant = EsquisseColors.StudioMutedLight,
    surfaceTint = EsquisseColors.StudioFloatingElevated,
    inverseSurface = EsquisseColors.StudioPaperDefault,
    inverseOnSurface = EsquisseColors.StudioInk,
    error = EsquisseColors.StudioDanger,
    onError = EsquisseColors.StudioInk,
    errorContainer = Color(0xFF5C2B29),
    onErrorContainer = Color(0xFFFFDAD6),
    outline = EsquisseColors.StudioOutline,
    outlineVariant = EsquisseColors.StudioBorder,
    scrim = Color.Black,
    surfaceBright = Color(0xFF3A3A40),
    surfaceDim = EsquisseColors.StudioInk,
    surfaceContainerLowest = Color(0xFF18181A),
    surfaceContainerLow = EsquisseColors.StudioInk,
    surfaceContainer = EsquisseColors.StudioWorkspaceBg,
    surfaceContainerHigh = EsquisseColors.StudioFloatingElevated,
    surfaceContainerHighest = Color(0xFF333338),
)

/** Tous les rôles sont fixés : un rôle oublié reprendrait les teintes mauves de Material. */
val EsquisseStationeryLightColorScheme: ColorScheme = lightColorScheme(
    primary = EsquisseColors.StationeryAccentInk,
    onPrimary = EsquisseColors.StationeryCard,
    primaryContainer = Color(0xFFF4E4C8),
    onPrimaryContainer = EsquisseColors.StationeryInk,
    inversePrimary = EsquisseColors.StudioAccent,
    secondary = EsquisseColors.StationeryAccentInk,
    onSecondary = EsquisseColors.StationeryCard,
    secondaryContainer = EsquisseColors.StationerySurface,
    onSecondaryContainer = EsquisseColors.StationeryInk,
    tertiary = EsquisseColors.StationeryMuted,
    onTertiary = EsquisseColors.StationeryCard,
    tertiaryContainer = EsquisseColors.StationeryBorder,
    onTertiaryContainer = EsquisseColors.StationeryInk,
    background = EsquisseColors.StationeryBg,
    onBackground = EsquisseColors.StationeryInk,
    surface = EsquisseColors.StationeryBg,
    onSurface = EsquisseColors.StationeryInk,
    surfaceVariant = EsquisseColors.StationerySurface,
    onSurfaceVariant = EsquisseColors.StationeryMuted,
    surfaceTint = EsquisseColors.StationerySurface,
    inverseSurface = EsquisseColors.StudioInk,
    inverseOnSurface = EsquisseColors.StationeryBg,
    error = EsquisseColors.StationeryDanger,
    onError = EsquisseColors.StationeryCard,
    errorContainer = Color(0xFFF9DEDC),
    onErrorContainer = Color(0xFF410E0B),
    outline = EsquisseColors.StationeryMuted,
    outlineVariant = EsquisseColors.StationeryBorder,
    scrim = Color.Black,
    surfaceBright = EsquisseColors.StationeryCard,
    surfaceDim = Color(0xFFE3DFD6),
    surfaceContainerLowest = EsquisseColors.StationeryCard,
    surfaceContainerLow = EsquisseColors.StationeryBg,
    surfaceContainer = EsquisseColors.StationerySurface,
    surfaceContainerHigh = EsquisseColors.StationeryBg,
    surfaceContainerHighest = Color(0xFFE5E1D8),
)

/** Ambiance « Studio neutre » : toile, Atelier, et leurs dialogues, menus et champs. Indépendante du thème du système. */
@Composable
fun EsquisseStudioTheme(content: @Composable () -> Unit) {
    MaterialTheme(colorScheme = EsquisseStudioDarkColorScheme, typography = MaterialTheme.typography, shapes = MaterialTheme.shapes) {
        // Interligne relatif : les petits textes du studio n'héritent pas des 24 sp fixes de Material.
        CompositionLocalProvider(
            LocalContentColor provides EsquisseColors.StudioPaperDefault,
            LocalTextStyle provides LocalTextStyle.current.copy(lineHeight = 1.35.em),
            content = content,
        )
    }
}

/** Ambiance claire de la galerie, pour un écran papier affiché par-dessus la toile. */
@Composable
fun EsquisseStationeryTheme(content: @Composable () -> Unit) {
    MaterialTheme(colorScheme = EsquisseStationeryLightColorScheme, typography = MaterialTheme.typography, shapes = MaterialTheme.shapes) {
        CompositionLocalProvider(LocalContentColor provides EsquisseColors.StationeryInk, content = content)
    }
}
