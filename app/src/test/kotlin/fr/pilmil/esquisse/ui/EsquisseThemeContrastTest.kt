package fr.pilmil.esquisse.ui

import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.compositeOver
import androidx.compose.ui.graphics.luminance
import org.junit.Assert.assertTrue
import org.junit.Test

/** Paires de couleurs réellement composées : 4,5:1 pour le texte, 3:1 pour les icônes et contours porteurs d'état. */
class EsquisseThemeContrastTest {
    private fun ratio(front: Color, back: Color): Float {
        val a = front.compositeOver(back).luminance() + 0.05f
        val b = back.luminance() + 0.05f
        return maxOf(a, b) / minOf(a, b)
    }

    private fun check(name: String, front: Color, back: Color, min: Float) {
        val r = ratio(front, back)
        assertTrue("$name : $r < $min", r >= min)
    }

    private val floating = EsquisseColors.StudioFloatingBg.compositeOver(EsquisseColors.StudioWorkspaceBg)
    private val floatingOnPaper = EsquisseColors.StudioFloatingBg.compositeOver(EsquisseColors.StudioPaperDefault)
    private val elevated = EsquisseColors.StudioFloatingElevated

    @Test
    fun studioTextsAreReadableOnEverySurface() {
        listOf(floating, floatingOnPaper, elevated).forEach { back ->
            check("texte", EsquisseColors.StudioPaperDefault, back, 4.5f)
            check("secondaire", EsquisseColors.StudioMutedLight, back, 4.5f)
            check("accent", EsquisseColors.StudioAccent, back, 4.5f)
            check("danger", EsquisseColors.StudioDanger, back, 4.5f)
            check("choix retenu", EsquisseColors.StudioAccent, EsquisseColors.StudioSelectedBg.compositeOver(back), 4.5f)
        }
    }

    @Test
    fun studioOutlinesAndDimmedIconsStayVisible() {
        listOf(floating, floatingOnPaper, elevated).forEach { back ->
            check("contour", EsquisseColors.StudioOutline, back, 3f)
            check("grisé", EsquisseColors.StudioDimmed, back, 3f)
        }
    }

    @Test
    fun darkSchemePairsAreReadable() {
        val c = EsquisseStudioDarkColorScheme
        listOf(
            Triple("primary", c.onPrimary, c.primary),
            Triple("primaryContainer", c.onPrimaryContainer, c.primaryContainer),
            Triple("secondaryContainer", c.onSecondaryContainer, c.secondaryContainer),
            Triple("surface", c.onSurface, c.surface),
            Triple("surfaceVariant", c.onSurfaceVariant, c.surfaceVariant),
            Triple("dialogue", c.onSurfaceVariant, c.surfaceContainerHigh),
            Triple("menu", c.onSurface, c.surfaceContainer),
            Triple("champ", c.onSurfaceVariant, c.surfaceContainerHighest),
            Triple("bouton de dialogue", c.primary, c.surfaceContainerHigh),
            Triple("erreur", c.error, c.surfaceContainerHigh),
            Triple("errorContainer", c.onErrorContainer, c.errorContainer),
            Triple("inverse", c.inverseOnSurface, c.inverseSurface),
        ).forEach { (name, front, back) -> check(name, front, back, 4.5f) }
        check("outline", c.outline, c.surfaceContainerHigh, 3f)
    }

    @Test
    fun lightSchemePairsAreReadable() {
        val c = EsquisseStationeryLightColorScheme
        listOf(
            Triple("primary", c.onPrimary, c.primary),
            Triple("primaryContainer", c.onPrimaryContainer, c.primaryContainer),
            Triple("secondaryContainer", c.onSecondaryContainer, c.secondaryContainer),
            Triple("tertiary", c.onTertiary, c.tertiary),
            Triple("tertiaryContainer", c.onTertiaryContainer, c.tertiaryContainer),
            Triple("surface", c.onSurface, c.surface),
            Triple("surfaceVariant", c.onSurfaceVariant, c.surfaceVariant),
            Triple("dialogue", c.onSurfaceVariant, c.surfaceContainerHigh),
            Triple("menu", c.onSurface, c.surfaceContainer),
            Triple("champ", c.onSurfaceVariant, c.surfaceContainerHighest),
            Triple("bouton de dialogue", c.primary, c.surfaceContainerHigh),
            Triple("erreur", c.error, c.surfaceContainerHigh),
            Triple("onError", c.onError, c.error),
            Triple("errorContainer", c.onErrorContainer, c.errorContainer),
            Triple("inverse", c.inverseOnSurface, c.inverseSurface),
        ).forEach { (name, front, back) -> check(name, front, back, 4.5f) }
        check("outline", c.outline, c.surfaceContainerHigh, 3f)
    }

    @Test
    fun stationeryTextsAreReadable() {
        listOf(EsquisseColors.StationeryBg, EsquisseColors.StationerySurface, EsquisseColors.StationeryCard).forEach { back ->
            check("encre", EsquisseColors.StationeryInk, back, 4.5f)
            check("secondaire", EsquisseColors.StationeryMuted, back, 4.5f)
            check("accent", EsquisseColors.StationeryAccentInk, back, 4.5f)
            check("danger", EsquisseColors.StationeryDanger, back, 4.5f)
        }
    }

    @Test
    fun labelsOnColorSwatchesAreReadableWhateverTheColor() {
        for (r in 0..255 step 15) for (g in 0..255 step 15) for (b in 0..255 step 15) {
            val argb = (0xFF shl 24) or (r shl 16) or (g shl 8) or b
            check(colorHex(argb), inkOn(argb), Color(argb), 4.5f)
        }
    }
}
