package fr.pilmil.esquisse.ui

import android.view.MotionEvent
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameMillis
import androidx.compose.ui.ExperimentalComposeUiApi
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInteropFilter
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.RawSampleBuffer
import fr.pilmil.esquisse.input.CalibrationTool
import fr.pilmil.esquisse.input.MotionEventConverter
import fr.pilmil.esquisse.prefs.CalibrationMeasure
import fr.pilmil.esquisse.prefs.GestureProfiles
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/** Durée d'un geste ; deux gestes font la calibration de 10 secondes. */
private const val PHASE_MS = 5000L

/** Sous cette durée le moteur ne mesure rien (kCalibMinDurationMs) : le geste est à refaire. */
private const val MIN_PHASE_MS = 2000.0

/** Gestes capturés : `phase` 0 (trait lent), 1 (gribouillis), 2 (mesure faite). Hors état Compose sauf les compteurs. */
private class CalibrationCapture {
    val buffers = arrayOf(RawSampleBuffer(), RawSampleBuffer())
    val path = Path()
    private val batch = RawSampleBuffer()
    var phase by mutableIntStateOf(0)
    var contact by mutableIntStateOf(0)
    var frame by mutableIntStateOf(0)
    var touching by mutableStateOf(false)
    var tooShort by mutableStateOf(false)
    var wrongTool by mutableStateOf(false)
    val tool = CalibrationTool()

    fun onTouch(event: MotionEvent, onPhaseDone: () -> Unit) {
        if (phase > 1) return
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                wrongTool = !tool.accept(phase, MotionEventConverter.toPointerTool(event, 0))
                if (wrongTool) return
                buffers[phase].clear()
                path.reset()
                path.moveTo(event.x, event.y)
                append(event)
                tooShort = false
                touching = true
                contact++
            }
            MotionEvent.ACTION_MOVE -> if (touching) {
                append(event)
                path.lineTo(event.x, event.y)
                frame++
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> if (touching) finish(onPhaseDone)
        }
    }

    private fun append(event: MotionEvent) {
        MotionEventConverter.extractSamplesInto(event, batch, 0)
        val target = buffers[phase]
        for (i in 0 until batch.count) {
            val f = batch.floats
            val b = i * EsquisseConstants.SAMPLE_FLOAT_STRIDE
            target.add(f[b], f[b + 1], batch.timestamps[i], f[b + 2], f[b + 3], f[b + 4], f[b + 5])
        }
    }

    fun finish(onPhaseDone: () -> Unit) {
        if (!touching) return
        touching = false
        val b = buffers[phase]
        if (b.count < 2 || b.timestamps[b.count - 1] - b.timestamps[0] < MIN_PHASE_MS) {
            tooShort = true
            return
        }
        path.reset()
        phase++
        onPhaseDone()
    }

    fun restart() {
        buffers.forEach { it.clear() }
        path.reset()
        tooShort = false
        wrongTool = false
        phase = 0
    }
}

/**
 * Calibration guidée : deux gestes, puis les réglages mesurés pour le profil de l'outil employé (doigt ou stylet).
 * Rien n'est écrit avant « Appliquer » ; « Rétablir » dans la rubrique revient aux réglages d'avant.
 */
@OptIn(ExperimentalComposeUiApi::class)
@Composable
internal fun CalibrationDialog(
    profiles: GestureProfiles,
    onProfilesChange: (GestureProfiles) -> Unit,
    onDismiss: () -> Unit,
) {
    val capture = remember { CalibrationCapture() }
    val haptics = LocalHapticFeedback.current
    val density = LocalDensity.current.density
    var result by remember { mutableStateOf<Pair<CalibrationMeasure, Float>?>(null) }
    var progress by remember { mutableStateOf(0f) }
    val phaseDone = { haptics.performHapticFeedback(HapticFeedbackType.LongPress) }

    LaunchedEffect(capture.contact, capture.touching) {
        progress = 0f
        if (!capture.touching) return@LaunchedEffect
        val start = withFrameMillis { it }
        while (progress < 1f) {
            progress = withFrameMillis { (it - start).toFloat() / PHASE_MS }.coerceAtMost(1f)
        }
        capture.finish(phaseDone)
    }
    LaunchedEffect(capture.phase) {
        result = if (capture.phase < 2) {
            null
        } else {
            withContext(Dispatchers.Default) {
                EsquisseEngine.calibrate(capture.buffers[0], capture.buffers[1], density)
            }
        }
    }

    val target = if (capture.tool.isStylus) profiles.activeForStylus else profiles.activeForFinger
    Dialog(onDismissRequest = onDismiss) {
        Surface(
            color = EsquisseColors.StudioInk,
            shape = RoundedCornerShape(4.dp),
            tonalElevation = 0.dp,
            shadowElevation = 0.dp,
            modifier = Modifier.widthIn(max = 560.dp),
        ) {
            Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                val ink = EsquisseColors.StudioPaperDefault
                val accent = EsquisseColors.StudioAccent
                Text(stringResource(R.string.calib_title), color = ink, fontSize = 20.sp, fontFamily = FontFamily.Serif)
                if (capture.phase < 2) {
                    val instruction = stringResource(if (capture.phase == 0) R.string.calib_step_slow else R.string.calib_step_free)
                    Text("${capture.phase + 1}/2", color = ink, fontSize = 11.sp, fontFamily = FontFamily.Monospace)
                    Text(instruction, color = ink, fontSize = 14.sp)
                    if (capture.tooShort) {
                        Text(stringResource(R.string.calib_too_short), color = EsquisseColors.StudioDanger, fontSize = 12.sp)
                    }
                    if (capture.wrongTool) {
                        Text(stringResource(R.string.calib_same_tool), color = EsquisseColors.StudioDanger, fontSize = 12.sp)
                    }
                    val muted = EsquisseColors.StudioBorder
                    Canvas(
                        Modifier
                            .fillMaxWidth()
                            .height(260.dp)
                            .border(1.dp, muted)
                            .semantics { contentDescription = instruction }
                            .pointerInteropFilter {
                                capture.onTouch(it, phaseDone)
                                true
                            },
                    ) {
                        capture.frame // le tracé se redessine sans recomposer l'écran
                        if (capture.phase == 0) {
                            drawLine(muted, Offset(size.width * 0.08f, size.height / 2), Offset(size.width * 0.92f, size.height / 2), 2f)
                        }
                        drawPath(capture.path, ink, style = Stroke(3f))
                        drawLine(accent, Offset(0f, size.height - 2f), Offset(size.width * progress, size.height - 2f), 4f)
                    }
                } else {
                    val measured = result
                    if (measured != null) {
                        CalibrationSummary(measured.first, measured.second, profiles.byId(target)?.name.orEmpty())
                    }
                }
                Row(horizontalArrangement = Arrangement.End, modifier = Modifier.fillMaxWidth()) {
                    TextButton(onClick = onDismiss) { Text(stringResource(R.string.action_close), color = ink) }
                    val measured = result?.first
                    if (capture.phase >= 2) {
                        TextButton(onClick = { capture.restart() }) { Text(stringResource(R.string.calib_retry), color = ink) }
                        if (measured != null && !measured.isEmpty) {
                            TextButton(
                                onClick = {
                                    onProfilesChange(profiles.calibrated(target, measured))
                                    onDismiss()
                                },
                            ) { Text(stringResource(R.string.calib_apply), color = accent) }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun CalibrationSummary(measure: CalibrationMeasure, residualDp: Float, profileName: String) {
    val unmeasured = stringResource(R.string.calib_unchanged)
    val lines = listOfNotNull(
        stringResource(R.string.calib_profile_fmt, profileName),
        if (residualDp >= 0f) stringResource(R.string.calib_tremor_fmt, "%.2f".format(residualDp)) else null,
        stringResource(
            R.string.calib_smoothing_fmt,
            measure.stabilizationPct?.let { stringResource(R.string.settings_stabilization_fmt, it) } ?: unmeasured,
        ),
        measure.effectivePressureBounds?.let { (lo, hi) ->
            stringResource(R.string.calib_pressure_fmt, "%.2f".format(lo), "%.2f".format(hi))
        },
        measure.simSpeed?.let { (min, range) ->
            stringResource(R.string.calib_speed_fmt, "%.2f".format(min), "%.2f".format(min + range))
        },
    )
    lines.forEach {
        Text(it, color = EsquisseColors.StudioPaperDefault, fontSize = 13.sp, fontFamily = FontFamily.Monospace)
    }
}
