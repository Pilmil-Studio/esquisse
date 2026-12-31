package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.NonRestartableComposable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import fr.pilmil.core.platform.haptic.HapticFeedback
import fr.pilmil.esquisse.atelier.AnimationController
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.prefs.OnboardingState
import fr.pilmil.esquisse.prefs.OnboardingStep
import fr.pilmil.esquisse.prefs.UserPrefsData
import kotlinx.coroutines.CoroutineScope

/** Frise d’historique, variantes et timeline d’animation. */
@Composable
@NonRestartableComposable
internal fun BoxScope.SketchTimePanels(
    historyOpenState: MutableState<Boolean>,
    isFreeSketch: Boolean,
    controller: AtelierController,
    scope: CoroutineScope,
    phoneBarInset: Dp,
    chromeFade: ChromeFade,
    preferences: UserPrefsData,
    callbacks: SketchCallbacks,
    variantsOpenState: MutableState<Boolean>,
    feedback: FeedbackState,
    haptic: HapticFeedback,
    feuillet: FeuilletEntry,
    variantActions: VariantActions,
    animController: AnimationController,
    historyTickProvider: () -> Int,
) {
    var historyOpen by historyOpenState
    var variantsOpen by variantsOpenState
    // Frise d'historique escamotable
    if (historyOpen && !isFreeSketch) {
        HistoryStrip(
            controller = controller,
            onFork = { step -> historyOpen = false; controller.variantNameStep = step },
            onRestyle = { step, recolor -> historyOpen = false; controller.restyleStroke(step, recolor, scope) },
            onExportRange = { startStep, endStep ->
                historyOpen = false
                controller.exportTimelapse(scope, startStep, endStep)
            },
            onClose = { historyOpen = false },
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .navigationBarsPadding()
                .padding(bottom = 12.dp + phoneBarInset, start = 12.dp, end = 12.dp)
                .chromeAlpha(chromeFade),
            showIntroTip = TIP_HISTORY !in preferences.seenTips,
            onIntroTipSeen = { callbacks.onMarkTipSeen(TIP_HISTORY) },
            onOpenVariants = {
                historyOpen = false
                controller.loadVariants(scope)
                variantsOpen = true
            },
            onMessage = { feedback.show(it) },
            onStepTick = { haptic.tick() },
        )
    }

    VariantNameDialog(controller, scope)

    // Panneau des variantes (branches)
    if (variantsOpen && !isFreeSketch) {
        VariantsPanel(
            tree = controller.variantTree,
            currentId = feuillet.meta.id,
            actions = variantActions,
            onBoardExport = controller::shareVariantBoard,
            onRenderPreview = controller::renderVariantPreview,
            onLoadLayers = controller::linkableLayers,
            onTransferLayer = { src, layer, label -> controller.transferLayerFromVariant(src, layer, label) },
            onClose = { variantsOpen = false },
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .navigationBarsPadding()
                .padding(bottom = 12.dp + phoneBarInset, start = 12.dp, end = 12.dp),
        )
    }

    // Timeline d'animation image par image
    if (animController.active && !isFreeSketch) {
        AnimationStrip(
            anim = animController,
            changeTick = historyTickProvider,
            onExportGif = {
                animController.exportGif(scope) { file, rc ->
                    if (file != null) controller.offerExport(file, "image/gif")
                    else controller.reportError(rc)
                }
            },
            onExportMp4 = {
                animController.exportMp4(scope) { file, rc ->
                    if (file != null) controller.offerExport(file, "video/mp4")
                    else controller.reportError(rc)
                }
            },
            onClose = { animController.close() },
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .navigationBarsPadding()
                .padding(bottom = 12.dp + phoneBarInset, start = 12.dp, end = 12.dp)
                .chromeAlpha(chromeFade),
        )
    }
}

/** Choix d’onboarding et dialogues. */
@Composable
@NonRestartableComposable
internal fun BoxScope.SketchDialogs(
    onboardingState: OnboardingState,
    callbacks: SketchCallbacks,
    controller: AtelierController,
    scope: CoroutineScope,
    showAboutDialogState: MutableState<Boolean>,
    showGuideDialogState: MutableState<Boolean>,
    tracePickListState: MutableState<List<FeuilletEntry>?>,
    startTrace: (FeuilletEntry) -> Unit,
) {
    var showAboutDialog by showAboutDialogState
    var showGuideDialog by showGuideDialogState
    var tracePickList by tracePickListState
    // Étape 3 d'onboarding : choix Feuille vierge vs Briser la glace
    if (onboardingState.step == OnboardingStep.ICEBREAKER_CHOICE) {
        EsquisseStationeryTheme {
            IcebreakerChoiceOverlay(
                onChooseBlank = callbacks.onChooseBlankSheet,
                onChooseIcebreaker = callbacks.onChooseIcebreaker,
            )
        }
    }

    PendingArtworkExport(controller, scope)

    if (showAboutDialog) {
        EsquisseStationeryTheme { AboutDialog(onDismiss = { showAboutDialog = false }) }
    }
    if (showGuideDialog) {
        UserGuideDialog(onDismiss = { showGuideDialog = false })
    }
    tracePickList?.let { list ->
        TracePickerDialog(
            sheets = list,
            onPick = { e -> tracePickList = null; startTrace(e) },
            onDismiss = { tracePickList = null },
        )
    }
}
