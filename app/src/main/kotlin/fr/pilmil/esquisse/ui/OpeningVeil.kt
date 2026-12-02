package fr.pilmil.esquisse.ui

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.EnterTransition
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathMeasure
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R

/** Emblème papeterie d'Esquisse animé sur la progression [0f..1f] du trait en S. */
@Composable
fun EsquisseEmblem(
    strokeProgress: Float,
    modifier: Modifier = Modifier,
) {
    val progress = strokeProgress.coerceIn(0f, 1f)
    val fullPath = remember { Path() }
    val partialPath = remember { Path() }
    val pathMeasure = remember { PathMeasure() }

    Box(
        modifier = modifier
            .size(64.dp)
            .clip(RoundedCornerShape(18.dp))
            .background(
                Brush.linearGradient(
                    colors = listOf(Color(0xFFFAF7F2), Color(0xFFEFE9DE)),
                ),
            )
            .border(1.dp, EsquisseColors.StationeryBorder, RoundedCornerShape(18.dp)),
    ) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val s = size.minDimension
            val u = s / 108f

            // Grille tiers discrète
            val gridColor = Color(0xFFE2DCD0)
            val gw = 1.dp.toPx()
            drawLine(gridColor, Offset(0f, 42f * u), Offset(s, 42f * u), strokeWidth = gw)
            drawLine(gridColor, Offset(0f, 66f * u), Offset(s, 66f * u), strokeWidth = gw)
            drawLine(gridColor, Offset(42f * u, 0f), Offset(42f * u, s), strokeWidth = gw)
            drawLine(gridColor, Offset(66f * u, 0f), Offset(66f * u, s), strokeWidth = gw)

            // Courbe en S fidèle à ic_launcher_fg.xml
            fullPath.reset()
            fullPath.moveTo(31f * u, 73f * u)
            fullPath.cubicTo(37f * u, 53f * u, 46f * u, 52f * u, 55f * u, 54f * u)
            fullPath.cubicTo(64f * u, 56f * u, 71f * u, 50f * u, 77f * u, 36f * u)

            partialPath.reset()
            pathMeasure.setPath(fullPath, false)
            pathMeasure.getSegment(0f, pathMeasure.length * progress, partialPath, true)

            drawPath(
                path = partialPath,
                color = Color(0xFF1E6B7B),
                style = Stroke(width = 7.5f * u, cap = StrokeCap.Round),
            )

            // Point terre cuite à l'extrémité du trait
            val tipScale = ((progress - 0.65f) / 0.35f).coerceIn(0f, 1f)
            if (tipScale > 0f) {
                drawCircle(
                    color = Color(0xFFB85D38),
                    radius = 4.8f * u * tipScale,
                    center = Offset(77f * u, 36f * u),
                )
            }
        }
    }
}

/** Mini écran d'ouverture discret qui masque l'initialisation initiale et s'estompe en fondu. */
@Composable
fun AppOpeningVeil(visible: Boolean) {
    AnimatedVisibility(
        visible = visible,
        enter = EnterTransition.None,
        exit = fadeOut(tween(durationMillis = 280)),
    ) {
        val progress = remember { Animatable(0.15f) }
        LaunchedEffect(Unit) {
            progress.animateTo(
                targetValue = 1f,
                animationSpec = tween(durationMillis = 260, easing = FastOutSlowInEasing),
            )
        }

        Box(
            contentAlignment = Alignment.Center,
            modifier = Modifier
                .fillMaxSize()
                .background(EsquisseColors.StationeryBg)
                .pointerInput(Unit) {},
        ) {
            Column(
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.Center,
            ) {
                EsquisseEmblem(strokeProgress = progress.value)
                Spacer(modifier = Modifier.height(14.dp))
                Text(
                    text = stringResource(R.string.app_name),
                    color = EsquisseColors.StationeryInk,
                    fontFamily = FontFamily.Serif,
                    fontSize = 26.sp,
                    fontWeight = FontWeight.SemiBold,
                )
                Spacer(modifier = Modifier.height(4.dp))
                Text(
                    text = stringResource(R.string.gallery_subtitle),
                    color = EsquisseColors.StationeryMuted,
                    fontSize = 13.sp,
                )
            }
        }
    }
}

/** Voile court au-dessus de la SurfaceView lors de l'ouverture d'un feuillet depuis la galerie. */
@Composable
fun SheetOpeningVeil(
    visible: Boolean,
    paperColorArgb: Int,
) {
    AnimatedVisibility(
        visible = visible,
        enter = EnterTransition.None,
        exit = fadeOut(tween(durationMillis = 200)),
    ) {
        Box(
            contentAlignment = Alignment.Center,
            modifier = Modifier
                .fillMaxSize()
                .background(EsquisseColors.StudioWorkspaceBg),
        ) {
            Box(
                modifier = Modifier
                    .size(width = 52.dp, height = 68.dp)
                    .clip(RoundedCornerShape(10.dp))
                    .background(Color(paperColorArgb).copy(alpha = 0.85f))
                    .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(10.dp)),
            )
        }
    }
}

/** Voile de transition doux pour le retour Toile -> Galerie. */
@Composable
fun RouteTransitionVeil(visible: Boolean) {
    AnimatedVisibility(
        visible = visible,
        enter = fadeIn(tween(durationMillis = 140)),
        exit = fadeOut(tween(durationMillis = 180)),
    ) {
        Box(
            modifier = Modifier
                .fillMaxSize()
                .background(EsquisseColors.StationeryBg),
        )
    }
}
