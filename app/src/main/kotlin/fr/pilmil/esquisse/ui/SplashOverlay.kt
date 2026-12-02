package fr.pilmil.esquisse.ui

import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.EaseOutBack
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.size
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathMeasure
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

private val PaperWarmTop = Color(0xFFFAF7F2)
private val PaperWarmBottom = Color(0xFFEFE9DE)
private val GridLineColor = Color(0xFFE2DCD0)
private val StrokeTeal = Color(0xFF1E6B7B)
private val DotTerracotta = Color(0xFFB85D38)
private val InkTitle = Color(0xFF2B2A28)

/**
 * Écran de démarrage animé reprenant la courbe de l'icône d'Esquisse sur papier chaud.
 * L'application sous-jacente continue son initialisation en parallèle.
 */
@Composable
fun EsquisseSplashOverlay(
    onAnimationSettled: () -> Unit = {},
    onFinished: () -> Unit,
) {
    val strokeProgress = remember { Animatable(0f) }
    val dotScale = remember { Animatable(0f) }
    val titleAlpha = remember { Animatable(0f) }
    val overlayAlpha = remember { Animatable(1f) }

    val fullPath = remember { Path() }
    val segmentPath = remember { Path() }
    val pathMeasure = remember { PathMeasure() }
    val loggedDraw = remember { booleanArrayOf(false) }

    fun logDiag(msg: String) {
        val since = android.os.SystemClock.elapsedRealtime() - android.os.Process.getStartElapsedRealtime()
        android.util.Log.i("EsqSplashDiag", "+${since}ms SplashOverlay.$msg")
    }

    LaunchedEffect(Unit) {
        logDiag("LaunchedEffect.start")
        val strokeJob = launch {
            logDiag("stroke.start")
            strokeProgress.animateTo(
                targetValue = 1f,
                animationSpec = tween(durationMillis = 320, easing = FastOutSlowInEasing),
            )
            logDiag("stroke.end")
        }
        launch {
            delay(80L)
            logDiag("title.start")
            titleAlpha.animateTo(
                targetValue = 1f,
                animationSpec = tween(durationMillis = 200, easing = FastOutSlowInEasing),
            )
            logDiag("title.end")
        }
        strokeJob.join()
        logDiag("dot.start")
        dotScale.animateTo(
            targetValue = 1f,
            animationSpec = tween(durationMillis = 140, easing = EaseOutBack),
        )
        logDiag("dot.end")
        // Monte l'application sous-jacente seulement une fois l'animation du logo terminée,
        // pour éviter qu'elle ne bloque le thread UI avant la première frame.
        onAnimationSettled()
        delay(80L)
        logDiag("fade.start")
        overlayAlpha.animateTo(
            targetValue = 0f,
            animationSpec = tween(durationMillis = 200, easing = FastOutSlowInEasing),
        )
        logDiag("fade.end")
        onFinished()
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .graphicsLayer { alpha = overlayAlpha.value }
            .background(Brush.linearGradient(listOf(PaperWarmTop, PaperWarmBottom))),
        contentAlignment = Alignment.Center,
    ) {
        Column(
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.Center,
        ) {
            Canvas(modifier = Modifier.size(176.dp)) {
                if (!loggedDraw[0]) {
                    loggedDraw[0] = true
                    logDiag("canvas.firstDraw stroke=${strokeProgress.value}")
                }
                val s = size.minDimension / 108f

                // Grille discrète façon carnet (identique à ic_launcher_bg).
                val gridStroke = 0.9f * s
                for (pos in floatArrayOf(42f, 66f)) {
                    drawLine(
                        color = GridLineColor,
                        start = Offset(0f, pos * s),
                        end = Offset(108f * s, pos * s),
                        strokeWidth = gridStroke,
                    )
                    drawLine(
                        color = GridLineColor,
                        start = Offset(pos * s, 0f),
                        end = Offset(pos * s, 108f * s),
                        strokeWidth = gridStroke,
                    )
                }

                // Courbe d'Esquisse : M31,73 C37,53 46,52 55,54 C64,56 71,50 77,36
                fullPath.reset()
                fullPath.moveTo(31f * s, 73f * s)
                fullPath.cubicTo(37f * s, 53f * s, 46f * s, 52f * s, 55f * s, 54f * s)
                fullPath.cubicTo(64f * s, 56f * s, 71f * s, 50f * s, 77f * s, 36f * s)

                pathMeasure.setPath(fullPath, forceClosed = false)
                segmentPath.reset()
                pathMeasure.getSegment(
                    startDistance = 0f,
                    stopDistance = pathMeasure.length * strokeProgress.value,
                    destination = segmentPath,
                    startWithMoveTo = true,
                )

                drawPath(
                    path = segmentPath,
                    color = StrokeTeal,
                    style = Stroke(width = 7.5f * s, cap = StrokeCap.Round),
                )

                if (dotScale.value > 0f) {
                    drawCircle(
                        color = DotTerracotta,
                        radius = 4.8f * s * dotScale.value,
                        center = Offset(77f * s, 36f * s),
                    )
                }
            }

            Spacer(modifier = Modifier.height(18.dp))

            Text(
                text = stringResource(R.string.app_name),
                color = InkTitle,
                fontSize = 26.sp,
                fontWeight = FontWeight.Medium,
                letterSpacing = 1.4.sp,
                modifier = Modifier.graphicsLayer { alpha = titleAlpha.value },
            )
        }
    }
}
