package fr.pilmil.esquisse.ui

import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.NonRestartableComposable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.LifecycleOwner
import fr.pilmil.core.platform.haptic.HapticFeedback
import fr.pilmil.esquisse.atelier.SelectionController
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.prefs.OnboardingState
import fr.pilmil.esquisse.prefs.OnboardingStep
import kotlinx.coroutines.delay

/** Cycle de vie de la toile, sauvegarde périodique et minuteurs. */
@Composable
@NonRestartableComposable
internal fun SketchSessionEffects(
    lifecycleOwner: LifecycleOwner,
    canvasView: EsquisseCanvasView,
    callbacks: SketchCallbacks,
    selection: SelectionController,
    flushView: () -> Unit,
    feuillet: FeuilletEntry,
    isStartedState: MutableState<Boolean>,
    onboardingState: OnboardingState,
    isFreeSketch: Boolean,
    freeSketchRemainingSecState: MutableState<Int?>,
    haptic: HapticFeedback,
    showToast: (String) -> Unit,
    msgFreeSketchDone: String,
) {
    var isStarted by isStartedState
    var freeSketchRemainingSec by freeSketchRemainingSecState
    DisposableEffect(lifecycleOwner, canvasView) {
        callbacks.onCanvasCreated(canvasView)
        val observer = LifecycleEventObserver { _, event ->
            when (event) {
                Lifecycle.Event.ON_START -> {
                    isStarted = true
                    canvasView.onHostStart()
                }
                Lifecycle.Event.ON_STOP -> {
                    isStarted = false
                    // Mise en arrière-plan pendant une transformation : on valide (rien ne se perd).
                    selection.commitIfTransforming()
                    flushView()
                    canvasView.onHostStop(feuillet.thumbFile)
                }
                else -> Unit
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose {
            lifecycleOwner.lifecycle.removeObserver(observer)
            callbacks.onCanvasCreated(null)
            flushView()
            selection.commitIfTransforming()
            canvasView.releaseAll(feuillet.thumbFile)
        }
    }

    LaunchedEffect(isStarted, canvasView) {
        while (isStarted) {
            delay(30_000L)
            if (isStarted) {
                canvasView.checkpoint()
            }
        }
    }

    // Passage automatique vers l'étape 3 dès que les 3 gestes du bac à sable sont cochés
    LaunchedEffect(onboardingState.step, onboardingState.allGesturesCompleted) {
        if (onboardingState.step == OnboardingStep.SANDBOX && onboardingState.allGesturesCompleted) {
            delay(900L)
            callbacks.onFinishSandbox()
        }
    }

    // Minuteur du mode Croquis libre
    LaunchedEffect(isFreeSketch) {
        if (!isFreeSketch) return@LaunchedEffect
        while (true) {
            delay(1000L)
            val current = freeSketchRemainingSec ?: break
            if (current <= 1) {
                freeSketchRemainingSec = null
                haptic.pulseWarning()
                showToast(msgFreeSketchDone)
                break
            } else {
                freeSketchRemainingSec = current - 1
            }
        }
    }
}
