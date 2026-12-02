package fr.pilmil.esquisse.ui

import android.animation.Animator
import android.animation.AnimatorListenerAdapter
import android.animation.ValueAnimator
import android.content.Context
import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PathMeasure
import android.graphics.Shader
import android.graphics.Typeface
import android.os.Process
import android.os.SystemClock
import android.text.TextPaint
import android.util.Log
import android.util.TypedValue
import android.view.View
import android.view.animation.PathInterpolator
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.EaseOutBack
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path as ComposePath
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.layout
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.BuildConfig
import fr.pilmil.esquisse.R
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeoutOrNull
import kotlin.math.roundToInt

private val PaperWarmTop = Color(0xFFFAF7F2)
private val PaperWarmBottom = Color(0xFFEFE9DE)
private val GridLineColor = Color(0xFFE2DCD0)
private val StrokeTeal = Color(0xFF1E6B7B)
private val DotTerracotta = Color(0xFFB85D38)
private val InkTitle = Color(0xFF2B2A28)

private val SplashTitleStyle = TextStyle(
    color = InkTitle,
    fontSize = 26.sp,
    fontWeight = FontWeight.Medium,
    letterSpacing = 1.4.sp,
)

/**
 * Vue native d'écran de démarrage dessinée dès la première image sans attendre l'initialisation
 * du runtime Compose (`AndroidComposeView` / `Recomposer`), tout en prolongeant pixel pour pixel
 * le dégradé et la grille centrée de `splash_window_background.xml`.
 */
class SplashOverlayView(
    context: Context,
    private val onAnimationSettled: () -> Unit,
    private val onFinished: () -> Unit,
) : View(context) {

    private val density = resources.displayMetrics.density
    private val emblemSizePx = 176f * density
    private val titleGapPx = 18f * density
    private val fastOutSlowIn = PathInterpolator(0.4f, 0f, 0.2f, 1f)
    private val brushEase = PathInterpolator(0.25f, 0.1f, 0.25f, 1f)
    private val easeOutBack = PathInterpolator(0.34f, 1.56f, 0.64f, 1f)

    private val bgPaint = Paint()
    private val gridPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0xFFE2DCD0.toInt()
        style = Paint.Style.STROKE
    }
    private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0xFF1E6B7B.toInt()
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
    }
    private val dotPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0xFFB85D38.toInt()
        style = Paint.Style.FILL
    }
    private val titleText = context.getString(R.string.app_name)
    private val titlePaint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0xFF2B2A28.toInt()
        textAlign = Paint.Align.CENTER
        textSize = TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_SP,
            26f,
            resources.displayMetrics,
        )
        typeface = Typeface.create(Typeface.DEFAULT, 500, false)
        letterSpacing = 1.4f / 26f
        alpha = 0
    }

    private val fullPath = Path()
    private val segmentPath = Path()
    private val pathMeasure = PathMeasure()
    private var pathLength = 0f
    private var dotCenterX = 0f
    private var dotCenterY = 0f
    private var dotMaxRadius = 0f
    private var emblemLeft = 0f
    private var emblemTop = 0f
    private var scaleUnit = 1f

    private var strokeProgress = 0f
    private var dotScale = 0f
    private var titleAlpha = 0f

    private var animatorsStarted = false
    private var settled = false
    private var settlePauseDone = false
    private var appReady = false
    private var fadeStarted = false
    private var loggedFirstDraw = false

    private var mountRequested = false

    private val strokeAnimator = ValueAnimator.ofFloat(0f, 1f).apply {
        duration = 750L
        interpolator = brushEase
        addUpdateListener {
            strokeProgress = it.animatedValue as Float
            invalidate()
        }
        addListener(object : AnimatorListenerAdapter() {
            override fun onAnimationEnd(animation: Animator) {
                if (isAttachedToWindow) dotAnimator.start()
            }
        })
    }

    private val titleAnimator = ValueAnimator.ofFloat(0f, 1f).apply {
        startDelay = 200L
        duration = 420L
        interpolator = fastOutSlowIn
        addUpdateListener {
            titleAlpha = it.animatedValue as Float
            titlePaint.alpha = (titleAlpha.coerceIn(0f, 1f) * 255f).roundToInt()
            invalidate()
        }
    }

    private val dotAnimator = ValueAnimator.ofFloat(0f, 1f).apply {
        duration = 220L
        interpolator = easeOutBack
        addUpdateListener {
            dotScale = it.animatedValue as Float
            invalidate()
        }
        addListener(object : AnimatorListenerAdapter() {
            override fun onAnimationEnd(animation: Animator) {
                if (!isAttachedToWindow || settled) return
                settled = true
                // Monte Compose/EsquisseApp après la fin du tracé pour garantir 60 fps constants pendant l'animation.
                triggerMountApp()
                postDelayed(settlePauseRunnable, 80L)
                postDelayed(revealTimeoutRunnable, 1200L)
            }
        })
    }

    private val mountAppRunnable = Runnable { triggerMountApp() }

    private fun triggerMountApp() {
        if (mountRequested) return
        mountRequested = true
        if (BuildConfig.DIAGNOSTIC_LOGS) {
            val ms = SystemClock.elapsedRealtime() - Process.getStartElapsedRealtime()
            Log.i("EsqStart", "+${ms}ms splash.mountApp")
        }
        onAnimationSettled()
    }

    private val settlePauseRunnable = Runnable {
        settlePauseDone = true
        maybeStartFadeOut()
    }

    private val revealTimeoutRunnable = Runnable {
        appReady = true
        maybeStartFadeOut()
    }

    init {
        isClickable = true
        isFocusable = true
    }

    fun markAppReady() {
        appReady = true
        maybeStartFadeOut()
    }

    private fun maybeStartFadeOut() {
        if (!settled || !settlePauseDone || !appReady || fadeStarted || !isAttachedToWindow) return
        fadeStarted = true
        removeCallbacks(revealTimeoutRunnable)
        if (BuildConfig.DIAGNOSTIC_LOGS) {
            val ms = SystemClock.elapsedRealtime() - Process.getStartElapsedRealtime()
            Log.i("EsqStart", "+${ms}ms splash.fadeStart")
        }
        animate()
            .alpha(0f)
            .setDuration(200L)
            .setInterpolator(fastOutSlowIn)
            .withEndAction {
                if (BuildConfig.DIAGNOSTIC_LOGS) {
                    val ms = SystemClock.elapsedRealtime() - Process.getStartElapsedRealtime()
                    Log.i("EsqStart", "+${ms}ms splash.finished")
                }
                onFinished()
            }
            .start()
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        if (w <= 0 || h <= 0) return
        bgPaint.shader = LinearGradient(
            0f,
            0f,
            w.toFloat(),
            h.toFloat(),
            0xFFFAF7F2.toInt(),
            0xFFEFE9DE.toInt(),
            Shader.TileMode.CLAMP,
        )
        emblemLeft = (w - emblemSizePx) / 2f
        emblemTop = (h - emblemSizePx) / 2f
        scaleUnit = emblemSizePx / 108f

        gridPaint.strokeWidth = 0.9f * scaleUnit
        strokePaint.strokeWidth = 7.5f * scaleUnit
        dotCenterX = emblemLeft + 77f * scaleUnit
        dotCenterY = emblemTop + 36f * scaleUnit
        dotMaxRadius = 4.8f * scaleUnit

        fullPath.reset()
        fullPath.moveTo(emblemLeft + 31f * scaleUnit, emblemTop + 73f * scaleUnit)
        fullPath.cubicTo(
            emblemLeft + 37f * scaleUnit,
            emblemTop + 53f * scaleUnit,
            emblemLeft + 46f * scaleUnit,
            emblemTop + 52f * scaleUnit,
            emblemLeft + 55f * scaleUnit,
            emblemTop + 54f * scaleUnit,
        )
        fullPath.cubicTo(
            emblemLeft + 64f * scaleUnit,
            emblemTop + 56f * scaleUnit,
            emblemLeft + 71f * scaleUnit,
            emblemTop + 50f * scaleUnit,
            emblemLeft + 77f * scaleUnit,
            emblemTop + 36f * scaleUnit,
        )
        pathMeasure.setPath(fullPath, false)
        pathLength = pathMeasure.length
    }

    override fun onDraw(canvas: Canvas) {
        if (BuildConfig.DIAGNOSTIC_LOGS && !loggedFirstDraw) {
            loggedFirstDraw = true
            val ms = SystemClock.elapsedRealtime() - Process.getStartElapsedRealtime()
            Log.i("EsqStart", "+${ms}ms splash.firstDraw")
        }
        canvas.drawRect(0f, 0f, width.toFloat(), height.toFloat(), bgPaint)

        // Grille discrète façon carnet (alignée au pixel près avec splash_window_background.xml).
        val p1 = 42f * scaleUnit
        val p2 = 66f * scaleUnit
        canvas.drawLine(emblemLeft, emblemTop + p1, emblemLeft + emblemSizePx, emblemTop + p1, gridPaint)
        canvas.drawLine(emblemLeft, emblemTop + p2, emblemLeft + emblemSizePx, emblemTop + p2, gridPaint)
        canvas.drawLine(emblemLeft + p1, emblemTop, emblemLeft + p1, emblemTop + emblemSizePx, gridPaint)
        canvas.drawLine(emblemLeft + p2, emblemTop, emblemLeft + p2, emblemTop + emblemSizePx, gridPaint)

        if (strokeProgress > 0f && pathLength > 0f) {
            segmentPath.reset()
            pathMeasure.getSegment(0f, pathLength * strokeProgress, segmentPath, true)
            canvas.drawPath(segmentPath, strokePaint)
        }
        if (dotScale > 0f) {
            canvas.drawCircle(dotCenterX, dotCenterY, dotMaxRadius * dotScale, dotPaint)
        }
        if (titleAlpha > 0f) {
            val titleTop = emblemTop + emblemSizePx + titleGapPx
            val baseline = titleTop - titlePaint.fontMetrics.ascent
            canvas.drawText(titleText, width / 2f, baseline, titlePaint)
        }

        if (!animatorsStarted) {
            animatorsStarted = true
            if (BuildConfig.DIAGNOSTIC_LOGS) {
                val ms = SystemClock.elapsedRealtime() - Process.getStartElapsedRealtime()
                Log.i("EsqStart", "+${ms}ms splash.animStart")
            }
            strokeAnimator.start()
            titleAnimator.start()
        }
    }

    override fun onDetachedFromWindow() {
        removeCallbacks(mountAppRunnable)
        removeCallbacks(settlePauseRunnable)
        removeCallbacks(revealTimeoutRunnable)
        strokeAnimator.cancel()
        titleAnimator.cancel()
        dotAnimator.cancel()
        animate().cancel()
        super.onDetachedFromWindow()
    }
}

/**
 * Écran de démarrage animé reprenant la courbe de l'icône d'Esquisse sur papier chaud.
 */
@Composable
fun EsquisseSplashOverlay(
    readyToReveal: Boolean = true,
    onAnimationSettled: () -> Unit = {},
    onFinished: () -> Unit,
) {
    val strokeProgress = remember { Animatable(0f) }
    val dotScale = remember { Animatable(0f) }
    val titleAlpha = remember { Animatable(0f) }
    val overlayAlpha = remember { Animatable(1f) }
    val latestReady by rememberUpdatedState(readyToReveal)

    val fullPath = remember { ComposePath() }
    val segmentPath = remember { ComposePath() }
    val pathMeasure = remember { androidx.compose.ui.graphics.PathMeasure() }
    val cachedSize = remember { floatArrayOf(-1f) }

    LaunchedEffect(Unit) {
        val strokeJob = launch {
            strokeProgress.animateTo(
                targetValue = 1f,
                animationSpec = tween(durationMillis = 320, easing = FastOutSlowInEasing),
            )
        }
        launch {
            delay(80L)
            titleAlpha.animateTo(
                targetValue = 1f,
                animationSpec = tween(durationMillis = 200, easing = FastOutSlowInEasing),
            )
        }
        strokeJob.join()
        dotScale.animateTo(
            targetValue = 1f,
            animationSpec = tween(durationMillis = 140, easing = EaseOutBack),
        )
        onAnimationSettled()
        val settlePause = launch { delay(80L) }
        withTimeoutOrNull(1200L) {
            snapshotFlow { latestReady }.first { it }
        }
        settlePause.join()
        overlayAlpha.animateTo(
            targetValue = 0f,
            animationSpec = tween(durationMillis = 200, easing = FastOutSlowInEasing),
        )
        onFinished()
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .graphicsLayer { alpha = overlayAlpha.value }
            .background(Brush.linearGradient(listOf(PaperWarmTop, PaperWarmBottom)))
            .pointerInput(Unit) {},
        contentAlignment = Alignment.Center,
    ) {
        Canvas(
            modifier = Modifier
                .align(Alignment.Center)
                .size(176.dp),
        ) {
            val minDim = size.minDimension
            val s = minDim / 108f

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

            if (cachedSize[0] != minDim) {
                cachedSize[0] = minDim
                fullPath.reset()
                fullPath.moveTo(31f * s, 73f * s)
                fullPath.cubicTo(37f * s, 53f * s, 46f * s, 52f * s, 55f * s, 54f * s)
                fullPath.cubicTo(64f * s, 56f * s, 71f * s, 50f * s, 77f * s, 36f * s)
                pathMeasure.setPath(fullPath, forceClosed = false)
            }

            val progress = strokeProgress.value
            if (progress > 0f) {
                segmentPath.reset()
                pathMeasure.getSegment(
                    startDistance = 0f,
                    stopDistance = pathMeasure.length * progress,
                    destination = segmentPath,
                    startWithMoveTo = true,
                )
                drawPath(
                    path = segmentPath,
                    color = StrokeTeal,
                    style = Stroke(width = 7.5f * s, cap = StrokeCap.Round),
                )
            }

            if (dotScale.value > 0f) {
                drawCircle(
                    color = DotTerracotta,
                    radius = 4.8f * s * dotScale.value,
                    center = Offset(77f * s, 36f * s),
                )
            }
        }

        BasicText(
            text = stringResource(R.string.app_name),
            style = SplashTitleStyle,
            modifier = Modifier
                .align(Alignment.Center)
                .layout { measurable, constraints ->
                    val placeable = measurable.measure(constraints)
                    val offsetY = 106.dp.roundToPx() + placeable.height / 2
                    layout(placeable.width, placeable.height) {
                        placeable.placeRelative(0, offsetY)
                    }
                }
                .graphicsLayer { alpha = titleAlpha.value },
        )
    }
}
