package fr.pilmil.esquisse.ui

import android.content.Context
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableIntState
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.NonRestartableComposable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.SelectionController
import fr.pilmil.esquisse.atelier.SelectionShape
import fr.pilmil.esquisse.prefs.QuickMenuAction
import fr.pilmil.esquisse.prefs.UserPrefsData
import fr.pilmil.esquisse.prefs.WorkspaceLayoutStore
import fr.pilmil.esquisse.reference.ReferenceState
import fr.pilmil.esquisse.ui.workspace.WorkspacePrototypeHost
import fr.pilmil.esquisse.ui.workspace.shouldComposeWorkspaceHost

@Composable
@NonRestartableComposable
internal fun BoxScope.SketchWorkspacePrototype(
    context: Context,
    controller: AtelierController,
    preferences: UserPrefsData,
    isFreeSketch: Boolean,
    activeBrushState: MutableIntState,
    activeCustomBrushIdState: MutableState<String?>,
    activeExtendedBrushIdState: MutableState<String?>,
    isEraserSelectedState: MutableState<Boolean>,
    selectedColorState: MutableIntState,
    previousColorState: MutableIntState,
    callbacks: SketchCallbacks,
    runQuickAction: (QuickMenuAction) -> Unit,
    activePopoverState: MutableState<ActivePopover>,
) {
    var activeBrush by activeBrushState
    var activeCustomBrushId by activeCustomBrushIdState
    var activeExtendedBrushId by activeExtendedBrushIdState
    var isEraserSelected by isEraserSelectedState
    var selectedColor by selectedColorState
    var previousColor by previousColorState
    val activePopover by activePopoverState
    // Prototype du lot G : interrupteur lu ici (rarement modifié), hôte non composé quand il est éteint.
    val workspaceStore = remember { WorkspaceLayoutStore(context) }
    val workspaceProtoOn by workspaceStore.enabled.collectAsState(initial = false)
    if (shouldComposeWorkspaceHost(workspaceProtoOn, isFreeSketch)) {
        WorkspacePrototypeHost(
            store = workspaceStore,
            controller = controller,
            handedness = preferences.handedness,
            quickSlots = preferences.quickMenuSlots,
            activeBrushProvider = { activeBrush },
            colorProvider = { selectedColor },
            previousColorProvider = { previousColor },
            recentColors = preferences.recentColors,
            onSelectBrush = { id ->
                activeCustomBrushId = null
                activeExtendedBrushId = null
                activeBrush = id
                isEraserSelected = false
            },
            onColorPreview = { argb ->
                selectedColor = argb
                isEraserSelected = false
            },
            onColorCommit = { argb ->
                if (argb != selectedColor) previousColor = selectedColor
                selectedColor = argb
                isEraserSelected = false
                callbacks.onCommitColor(argb)
            },
            onQuickAction = { act -> runQuickAction(act) },
            hidePinned = activePopover != ActivePopover.NONE,
        )
    }
}

/** Menu rapide et barres de sélection. */
@Composable
@NonRestartableComposable
internal fun BoxScope.SketchQuickMenuAndSelection(
    quickMenuOpenState: MutableState<Boolean>,
    isFreeSketch: Boolean,
    preferences: UserPrefsData,
    callbacks: SketchCallbacks,
    runQuickAction: (QuickMenuAction) -> Unit,
    selection: SelectionController,
    phoneBarInset: Dp,
    chromeFade: ChromeFade,
) {
    var quickMenuOpen by quickMenuOpenState
    if (quickMenuOpen && !isFreeSketch) {
        QuickMenuOverlay(
            slots = preferences.quickMenuSlots,
            showIntroTip = preferences.quickMenuTipEnabled && TIP_QUICK_MENU !in preferences.seenTips,
            onIntroTipSeen = { callbacks.onMarkTipSeen(TIP_QUICK_MENU) },
            onAction = { act -> runQuickAction(act) },
            onSlotsChange = callbacks.onQuickMenuSlotsChange,
            onDismiss = { quickMenuOpen = false },
        )
    }

    // Barres d'actions de la sélection (en bas) : sélection ou transformation
    if (!isFreeSketch && selection.active) {
        val barModifier = Modifier
            .align(Alignment.BottomCenter)
            .navigationBarsPadding()
            .padding(bottom = 12.dp + phoneBarInset, start = 12.dp, end = 12.dp)
            .chromeAlpha(chromeFade)
        if (selection.transforming) {
            TransformBar(selection, barModifier)
        } else {
            SelectionBar(selection, barModifier)
        }
    }
}

/** Référence fermée, travail en cours, remplissage et consigne de sélection. */
@Composable
@NonRestartableComposable
internal fun BoxScope.SketchStatusPills(
    referenceRemovedState: MutableState<ReferenceState?>,
    referenceStateState: MutableState<ReferenceState?>,
    persistReference: (ReferenceState?) -> Unit,
    phoneBarInset: Dp,
    controller: AtelierController,
    fillActiveState: MutableState<Boolean>,
    isFreeSketch: Boolean,
    fillGap: Int,
    statusTop: Dp,
    selection: SelectionController,
    selectionVersion: Int,
    chromeFade: ChromeFade,
) {
    var referenceRemoved by referenceRemovedState
    var referenceState by referenceStateState
    var fillActive by fillActiveState
    // Référence fermée : message annulable quelques secondes.
    val removedRef = referenceRemoved
    if (removedRef != null) {
        StatusPill(
            text = stringResource(R.string.reference_removed),
            actionLabel = stringResource(R.string.reference_undo),
            onAction = {
                referenceRemoved = null
                referenceState = removedRef
                persistReference(removedRef)
            },
            modifier = Modifier.align(Alignment.BottomCenter).navigationBarsPadding().padding(bottom = 24.dp + phoneBarInset),
        )
    }

    // Travail en cours (importation, exports) ou outil de remplissage actif
    if (controller.busyLabel != null || (fillActive && !isFreeSketch)) {
        FillToolStatus(
            controller, fillGap, { fillActive = false },
            Modifier.align(Alignment.TopCenter).statusBarsPadding().padding(top = statusTop),
        )
    } else if (selection.active && !selection.transforming && !isFreeSketch &&
        selectionVersion >= 0 && !selection.model.hasSelection
    ) {
        StatusPill(
            text = stringResource(
                when (selection.shape) {
                    SelectionShape.LASSO -> R.string.sel_hint
                    SelectionShape.RECT -> R.string.sel_hint_rect
                    SelectionShape.ELLIPSE -> R.string.sel_hint_ellipse
                    SelectionShape.WAND -> R.string.sel_hint_wand
                },
            ),
            actionLabel = null,
            onAction = {},
            modifier = Modifier.align(Alignment.TopCenter).statusBarsPadding().padding(top = statusTop).chromeAlpha(chromeFade),
        )
    }
}
