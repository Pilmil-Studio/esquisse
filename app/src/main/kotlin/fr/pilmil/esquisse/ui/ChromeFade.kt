package fr.pilmil.esquisse.ui

import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.Spring
import androidx.compose.animation.core.spring
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.graphicsLayer

/** Opacité visée pour les barres : effacées pendant un trait, pleines sinon. */
internal fun chromeTargetAlpha(drawing: Boolean): Float = if (drawing) 0f else 1f

/**
 * Fondu des barres pendant le tracé. L'alpha vit dans un [Animatable] piloté hors composition (par
 * [setDrawing]) et n'est lu que dans la phase de dessin ([chromeAlpha]) : le fondu ne recompose plus l'écran,
 * donc ne vole plus de temps au thread UI qui cadence le trait. Même ressort que l'ancien animateFloatAsState.
 */
internal class ChromeFade {
    val alpha = Animatable(1f)

    suspend fun setDrawing(drawing: Boolean) {
        alpha.animateTo(chromeTargetAlpha(drawing), spring(visibilityThreshold = Spring.DefaultDisplacementThreshold))
    }
}

/** Applique l'alpha du fondu dans la phase de dessin (lambda de couche graphique), sans recomposition. */
internal fun Modifier.chromeAlpha(fade: ChromeFade): Modifier = graphicsLayer { alpha = fade.alpha.value }
