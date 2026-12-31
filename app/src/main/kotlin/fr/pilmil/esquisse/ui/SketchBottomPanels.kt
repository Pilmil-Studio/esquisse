package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.fillMaxSize
import android.graphics.Bitmap
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Close
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableIntState
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.NonRestartableComposable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.core.platform.haptic.HapticFeedback
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.SelectionController
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.prefs.ImportedFont
import fr.pilmil.esquisse.prefs.OnboardingState
import fr.pilmil.esquisse.reference.ReferenceState
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.Locale
import kotlin.math.max

@Composable
@NonRestartableComposable
internal fun BoxScope.SketchPromptBanner(
    promptBannerState: MutableState<String?>,
    onboardingState: OnboardingState,
    selection: SelectionController,
    phoneBarInset: Dp,
    chromeFade: ChromeFade,
) {
    var promptBanner by promptBannerState
    // Consigne d'amorce issue du dé (si ouverte avec une amorce)
    promptBanner?.let { bannerText ->
        if (!onboardingState.icebreakerActive && !selection.active) {
            Surface(
                color = EsquisseColors.StudioFloatingBg,
                shape = RoundedCornerShape(18.dp),
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .navigationBarsPadding()
                    .padding(bottom = 14.dp + phoneBarInset, start = 20.dp, end = 20.dp)
                    .widthIn(max = 540.dp)
                    .chromeAlpha(chromeFade)
                    .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp)),
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier.padding(start = 14.dp, end = 6.dp, top = 6.dp, bottom = 6.dp),
                ) {
                    Text(
                        text = bannerText,
                        color = EsquisseColors.StudioPaperDefault,
                        fontSize = 12.sp,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                    IconButton(
                        onClick = { promptBanner = null },
                        modifier = Modifier.size(48.dp),
                    ) {
                        Icon(
                            imageVector = Icons.Default.Close,
                            contentDescription = stringResource(R.string.action_close),
                            tint = EsquisseColors.StudioMutedLight,
                            modifier = Modifier.size(16.dp),
                        )
                    }
                }
            }
        }
    }
}

/** Sortie du plein écran. */
@Composable
@NonRestartableComposable
internal fun BoxScope.SketchFullScreenExit(
    fullScreenModeState: MutableState<Boolean>,
) {
    var fullScreenMode by fullScreenModeState
    Surface(
        color = EsquisseColors.StudioFloatingBg.copy(alpha = 0.85f),
        shape = CircleShape,
        modifier = Modifier
            .align(Alignment.TopEnd)
            .safeDrawingPadding()
            .padding(top = 10.dp, end = 12.dp)
            .border(1.dp, EsquisseColors.StudioBorder, CircleShape),
    ) {
        IconButton(
            onClick = { fullScreenMode = false },
            modifier = Modifier.size(48.dp),
        ) {
            Icon(
                imageVector = Icons.Default.FullscreenExit,
                contentDescription = stringResource(R.string.ux_plaisir_fullscreen_exit),
                tint = EsquisseColors.StudioPaperDefault,
            )
        }
    }
}

@Composable
@NonRestartableComposable
internal fun BoxScope.SketchFreeSketchBadge(
    freeSketchRemainingSecState: MutableState<Int?>,
) {
    var freeSketchRemainingSec by freeSketchRemainingSecState
    // Badge discret du minuteur en mode Croquis libre
    val remaining = freeSketchRemainingSec ?: 0
    val mm = remaining / 60
    val ss = remaining % 60
    val timeFormatted = String.format(Locale.ROOT, "%02d:%02d", mm, ss)
    Surface(
        color = EsquisseColors.StationeryCard,
        shape = RoundedCornerShape(20.dp),
        modifier = Modifier
            .align(Alignment.TopEnd)
            .safeDrawingPadding()
            .padding(top = 12.dp, end = 14.dp)
            .border(1.dp, EsquisseColors.StationeryBorder, RoundedCornerShape(20.dp)),
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier.padding(start = 14.dp, end = 6.dp, top = 6.dp, bottom = 6.dp),
        ) {
            Column {
                Text(
                    text = stringResource(R.string.free_sketch_title),
                    color = EsquisseColors.StationeryInk,
                    fontSize = 13.sp,
                    fontWeight = FontWeight.SemiBold,
                )
                Text(timeFormatted, color = EsquisseColors.StationeryMuted, fontSize = 12.sp)
            }
            IconButton(
                onClick = { freeSketchRemainingSec = null },
                modifier = Modifier.size(48.dp),
            ) {
                Icon(
                    imageVector = Icons.Default.Close,
                    contentDescription = stringResource(R.string.free_sketch_stop),
                    tint = EsquisseColors.StationeryInk,
                    modifier = Modifier.size(16.dp),
                )
            }
        }
    }
}

/** Barre de l’outil Texte. */
@Composable
@NonRestartableComposable
internal fun BoxScope.SketchTextToolBar(
    textToolState: MutableState<TextToolState>,
    selectedColorState: MutableIntState,
    controller: AtelierController,
    importedFontsState: MutableState<List<ImportedFont>>,
    fontNoticeState: MutableState<String?>,
    onImportFont: () -> Unit,
    phoneBarInset: Dp,
) {
    var textTool by textToolState
    val selectedColor by selectedColorState
    var importedFonts by importedFontsState
    var fontNotice by fontNoticeState
    if (textTool.active) {
        TextToolBar(
            state = textTool,
            onChange = { textTool = it },
            onCancel = { textTool = textTool.copy(active = false, editingLayerId = -1, argb = null) },
            onApply = {
                val tool = textTool
                when {
                    tool.editingLayerId >= 0 ->
                        controller.studio.updateTextLayer(tool.editingLayerId, tool.toLayerInfo(selectedColor))
                    tool.editable -> controller.studio.addTextLayer(tool.toLayerInfo(selectedColor))
                    else -> controller.renderText(
                        fontAssetName = tool.fontId,
                        text = tool.text,
                        x = tool.canvasX,
                        y = tool.canvasY,
                        fontPx = tool.fontSizePx,
                        argb = selectedColor,
                        align = tool.align,
                        angleDeg = tool.angleDeg,
                        newLayer = tool.newLayer,
                    )
                }
                textTool = textTool.copy(active = false, text = "", editingLayerId = -1, argb = null)
            },
            fonts = importedFonts,
            fontNotice = fontNotice,
            onImportFont = onImportFont,
            onDeleteFont = { font ->
                controller.studio.deleteFont(font.id) {
                    textTool = textTool.afterFontRemoved(font.id)
                    controller.studio.listFonts { importedFonts = it }
                }
            },
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .navigationBarsPadding()
                .padding(bottom = 12.dp + phoneBarInset, start = 12.dp, end = 12.dp),
        )
    }
}

@Composable
@NonRestartableComposable
internal fun BoxScope.SketchReferenceWindow(
    referenceStateState: MutableState<ReferenceState?>,
    referenceBitmapState: MutableState<Bitmap?>,
    referenceRevisionState: MutableIntState,
    referenceRemovedState: MutableState<ReferenceState?>,
    rootSizeState: MutableState<IntSize>,
    chromeFade: ChromeFade,
    persistReference: (ReferenceState?) -> Unit,
    feuillet: FeuilletEntry,
    scope: CoroutineScope,
    previousColorState: MutableIntState,
    selectedColorState: MutableIntState,
    isEraserSelectedState: MutableState<Boolean>,
    callbacks: SketchCallbacks,
    haptic: HapticFeedback,
    onAddImages: () -> Unit,
) {
    var referenceState by referenceStateState
    val referenceBitmap by referenceBitmapState
    val referenceRevision by referenceRevisionState
    var referenceRemoved by referenceRemovedState
    val rootSize by rootSizeState
    var previousColor by previousColorState
    var selectedColor by selectedColorState
    var isEraserSelected by isEraserSelectedState
    // Image de référence flottante : au-dessus de la toile, sous les barres et les popovers.
    val refState = referenceState
    if (refState != null) {
        ReferenceOverlay(
            bitmap = referenceBitmap,
            state = refState,
            screenW = rootSize.width.toFloat(),
            screenH = rootSize.height.toFloat(),
            drawingFade = { chromeFade.alpha.value },
            onCommit = { s ->
                applyReference(s, referenceStateState, referenceBitmapState, referenceRevisionState, persistReference)
            },
            onAddImages = onAddImages,
            onRemoveImage = {
                val next = fr.pilmil.esquisse.reference.ReferenceBoard.removeActive(refState)
                if (next != null) {
                    // Annulable comme la fermeture : le fichier n'est effacé qu'après le délai.
                    referenceRemoved = refState
                    applyReference(next, referenceStateState, referenceBitmapState, referenceRevisionState, persistReference)
                }
            },
            boardContent = {
                ReferenceGrid(
                    thumbs = rememberReferenceThumbs(feuillet.dir, refState.images, referenceRevision),
                    count = refState.images.size,
                    onPick = { index ->
                        applyReference(
                            fr.pilmil.esquisse.reference.ReferenceBoard.select(refState, index),
                            referenceStateState,
                            referenceBitmapState,
                            referenceRevisionState,
                            persistReference,
                        )
                    },
                    modifier = Modifier.fillMaxSize(),
                )
            },
            onColorPicked = { x, y, fallback ->
                val dir = feuillet.dir
                val revision = referenceRevision
                scope.launch {
                    val argb = withContext(Dispatchers.IO) {
                        fr.pilmil.esquisse.reference.ReferenceImageStore.sampleColor(dir, x, y, refState.activeFile)
                    } ?: fallback
                    if (referenceRevision == revision && referenceState != null) {
                        previousColor = selectedColor
                        selectedColor = argb
                        isEraserSelected = false
                        callbacks.onCommitColor(argb)
                        haptic.pulseClick()
                    }
                }
            },
            onClose = {
                referenceRemoved = refState
                referenceState = null
                persistReference(null)
            },
        )
    }
}
