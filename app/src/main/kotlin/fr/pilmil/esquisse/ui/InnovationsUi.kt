package fr.pilmil.esquisse.ui

import android.icu.text.MeasureFormat
import android.icu.util.Measure
import android.icu.util.MeasureUnit
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Close
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.minimumInteractiveComponentSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.Stable
import androidx.compose.runtime.State
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.listSaver
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.DisplayOptions
import fr.pilmil.esquisse.atelier.InnovationsController
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.innovations.BlindRadialHitTest
import fr.pilmil.esquisse.input.ViewTransform
import fr.pilmil.esquisse.prefs.QuickMenuAction
import fr.pilmil.esquisse.reference.ReferenceBoard
import kotlinx.coroutines.delay
import java.io.File

enum class ProportionGridMode(internal val fractions: List<Float>) {
    NONE(emptyList()),
    THIRDS(listOf(1f / 3f, 2f / 3f)),
    GOLDEN(listOf(0.381966f, 0.618034f)),
}

enum class HarmonyChoice { ZORN, TRIAD, COMPLEMENTARY, ANALOGOUS }

data class AtelierInnovationsState(
    val proportionGrid: ProportionGridMode = ProportionGridMode.NONE,
    val selectedHarmony: HarmonyChoice = HarmonyChoice.ZORN,
)

/** État du panneau, du menu radial et de la séance, tenu hors de l'écran de dessin. Seule la séance survit à une rotation. */
@Stable
class InnovationsHostState(
    studyPoseSec: Int = 0,
    studySession: Int = 0,
    vignette: Boolean = false,
    studyImages: List<String> = emptyList(),
    seenImages: List<String> = emptyList(),
) {
    var panel by mutableStateOf(AtelierInnovationsState())
    var panelOpen by mutableStateOf(false)
    var radialOpen by mutableStateOf(false)

    /** Durée d'une pose, 0 hors séance. */
    var studyPoseSec by mutableIntStateOf(studyPoseSec)
        private set

    /** Distingue deux séances lancées de suite. */
    var studySession by mutableIntStateOf(studySession)
        private set

    var vignette by mutableStateOf(vignette)

    /** Images de la séance, figées à sa première pose : un ajout ou un retrait ne décale pas les suivantes. */
    var studyImages by mutableStateOf(studyImages)
        private set

    /** Images réellement affichées pendant la séance, dans l'ordre. */
    private var seenImages = seenImages

    /** Planche contact à montrer (vide : aucune) et durée de la pose. */
    var contactImages by mutableStateOf<List<String>>(emptyList())
        private set
    var contactPoseSec = 0
        private set

    /** Fige la liste à la première pose et renvoie l'image à afficher, ou null (moins de deux images, ou retirée). */
    fun showPose(pose: Int, current: List<String>): String? {
        if (studyImages.isEmpty()) studyImages = current
        if (studyImages.size < 2) return null
        val image = studyImages[pose % studyImages.size]
        if (image !in current) return null
        if (image !in seenImages) seenImages = seenImages + image
        return image
    }

    /** [file] va recevoir une autre image : ce qui a été vu sous ce nom n'est plus là. Les poses gardent leur rang. */
    fun imageReplaced(file: String) {
        studyImages = studyImages.map { if (it == file) "" else it }
        seenImages = seenImages - file
        contactImages = contactImages - file
    }

    fun closeContactSheet() {
        contactImages = emptyList()
    }

    // Couleurs relevées sur la toile et couleur de départ des harmonies, figées à l'ouverture du panneau.
    private var canvasColors by mutableStateOf<List<Int>>(emptyList())
    private var harmonySeed by mutableIntStateOf(0)

    val swatches: List<Int>
        get() = InnovationsController.livePalette(canvasColors, harmonySeed, panel.selectedHarmony)

    fun open(selectedColor: Int, canvas: EsquisseCanvasView) {
        harmonySeed = selectedColor
        canvas.captureThumbnail(maxSide = 128) { canvasColors = InnovationsController.extractSwatchesFromBitmap(it) }
        panelOpen = true
    }

    fun startStudy(secondsPerPose: Int) {
        studyPoseSec = secondsPerPose
        studySession += 1
        studyImages = emptyList()
        seenImages = emptyList()
        contactImages = emptyList()
    }

    /** Fin de séance : planche contact des images vues et encore présentes. */
    fun endStudy(current: List<String> = emptyList()) {
        contactPoseSec = studyPoseSec
        contactImages = seenImages.filter { it in current }
        studyPoseSec = 0
    }

    companion object {
        val Saver = listSaver<InnovationsHostState, Any>(
            save = {
                listOf(
                    it.studyPoseSec,
                    it.studySession,
                    if (it.vignette) 1 else 0,
                    ArrayList(it.studyImages),
                    ArrayList(it.seenImages),
                )
            },
            restore = { saved ->
                InnovationsHostState(
                    saved[0] as Int,
                    saved[1] as Int,
                    saved[2] == 1,
                    (saved[3] as List<*>).filterIsInstance<String>(),
                    (saved[4] as List<*>).filterIsInstance<String>(),
                )
            },
        )
    }
}

@Composable
fun rememberInnovationsHostState(): InnovationsHostState =
    rememberSaveable(saver = InnovationsHostState.Saver) { InnovationsHostState() }

/** Ce que l'écran de dessin prête à la vignette et à la séance. */
class InnovationsLive(
    val canvasView: EsquisseCanvasView,
    val drawing: State<Boolean>,
    val revision: () -> Int,
    val fade: () -> Float,
    val feuilletDir: File,
    val images: List<String>,
    val showReference: (Int) -> Unit,
)

/** Séance chronométrée, vignette, menu radial et panneau, posés par-dessus la toile. */
@Composable
fun BoxScope.InnovationsOverlays(
    state: InnovationsHostState,
    display: DisplayOptions,
    topPadding: Dp,
    onSelectTool: (eraser: Boolean) -> Unit,
    onQuickAction: (QuickMenuAction) -> Unit,
    onPickSwatch: (Int) -> Unit,
    onPickStudyImages: () -> Unit,
    live: InnovationsLive,
    onToggleNegative: () -> Unit = {},
) {
    if (state.vignette) {
        LegibilityVignette(
            canvasView = live.canvasView,
            drawing = live.drawing,
            revision = live.revision,
            topPadding = topPadding,
            fade = live.fade,
            onClose = { state.vignette = false },
        )
    }
    if (state.contactImages.isNotEmpty()) {
        ContactSheetDialog(
            feuilletDir = live.feuilletDir,
            images = state.contactImages,
            secondsPerPose = state.contactPoseSec,
            onPick = { index ->
                live.showReference(live.images.indexOf(state.contactImages[index]))
                state.closeContactSheet()
            },
            onClose = state::closeContactSheet,
        )
    }
    if (state.studyPoseSec > 0) {
        key(state.studySession) {
            TimedStudy(
                secondsPerPose = state.studyPoseSec,
                onEnd = { state.endStudy(live.images) },
                totalPoses = ReferenceBoard.studyPoses(state.studyImages.ifEmpty { live.images }.size),
                onPose = { pose ->
                    state.showPose(pose, live.images)?.let { live.showReference(live.images.indexOf(it)) }
                },
                modifier = Modifier
                    .align(Alignment.TopCenter)
                    .statusBarsPadding()
                    .padding(top = topPadding, start = 12.dp, end = 12.dp),
            )
        }
    }
    if (state.radialOpen) {
        val actions = listOf(
            QuickMenuAction.EYEDROPPER,
            QuickMenuAction.UNDO,
            QuickMenuAction.REDO,
            QuickMenuAction.MIRROR,
            QuickMenuAction.GRAYSCALE,
            QuickMenuAction.LAYERS,
        )
        BlindRadialOverlay(
            sectorLabels = listOf(stringResource(R.string.tool_brush), stringResource(R.string.tool_eraser)) +
                actions.map { stringResource(quickMenuLabelRes(it)) },
            onSelectSector = { sector ->
                if (sector < 2) onSelectTool(sector == 1) else onQuickAction(actions[sector - 2])
            },
            onDismiss = { state.radialOpen = false },
        )
    }
    if (state.panelOpen) {
        InnovationsPanelDialog(
            state = state.panel,
            grayscale = display.grayscale,
            mirror = display.mirror,
            swatches = state.swatches,
            onStateChange = { state.panel = it },
            onGrayscaleChange = { onQuickAction(QuickMenuAction.GRAYSCALE) },
            onMirrorChange = { onQuickAction(QuickMenuAction.MIRROR) },
            onPickSwatch = onPickSwatch,
            onOpenRadialMenu = { state.radialOpen = true },
            onPickStudyImages = onPickStudyImages,
            negative = display.negative,
            onNegativeChange = { onToggleNegative() },
            onStartStudy = state::startStudy,
            vignette = state.vignette,
            onVignetteChange = { state.vignette = it },
            onDismiss = { state.panelOpen = false },
        )
    }
}

/** Le noir et blanc et le miroir appartiennent à l'affichage de la toile : le panneau les montre sans en garder copie. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun InnovationsPanelDialog(
    state: AtelierInnovationsState,
    grayscale: Boolean,
    mirror: Boolean,
    swatches: List<Int>,
    onStateChange: (AtelierInnovationsState) -> Unit,
    onGrayscaleChange: (Boolean) -> Unit,
    onMirrorChange: (Boolean) -> Unit,
    onPickSwatch: (Int) -> Unit,
    onOpenRadialMenu: () -> Unit,
    onPickStudyImages: () -> Unit,
    onStartStudy: (secondsPerPose: Int) -> Unit,
    onDismiss: () -> Unit,
    vignette: Boolean = false,
    onVignetteChange: (Boolean) -> Unit = {},
    negative: Boolean = false,
    onNegativeChange: (Boolean) -> Unit = {},
) {
    var poseSeconds by remember { mutableIntStateOf(60) }
    val locale = LocalConfiguration.current.locales[0]
    val durationFormat = remember(locale) { MeasureFormat.getInstance(locale, MeasureFormat.FormatWidth.SHORT) }
    AlertDialog(
        onDismissRequest = onDismiss,
        title = {
            Text(
                text = stringResource(R.string.innov_panel_title),
                modifier = Modifier.semantics { heading() },
            )
        },
        text = {
            Column(
                modifier = Modifier
                    .widthIn(max = 460.dp)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                SectionHeader(stringResource(R.string.innov_mirror_title))
                ToggleRow(stringResource(R.string.innov_mirror_bw), grayscale, onGrayscaleChange)
                ToggleRow(stringResource(R.string.innov_mirror_flip), mirror, onMirrorChange)
                ToggleRow(stringResource(R.string.planche_vignette), vignette, onVignetteChange)
                ToggleRow(stringResource(R.string.innov_mirror_negative), negative, onNegativeChange)
                FlowRow(
                    modifier = Modifier.selectableGroup(),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    listOf(
                        ProportionGridMode.NONE to R.string.innov_mirror_grid_none,
                        ProportionGridMode.THIRDS to R.string.innov_mirror_grid_thirds,
                        ProportionGridMode.GOLDEN to R.string.innov_mirror_grid_golden,
                    ).forEach { (mode, labelId) ->
                        FilterChip(
                            selected = state.proportionGrid == mode,
                            onClick = { onStateChange(state.copy(proportionGrid = mode)) },
                            label = { Text(stringResource(labelId)) },
                            modifier = Modifier.minimumInteractiveComponentSize(),
                        )
                    }
                }

                HorizontalDivider()
                SectionHeader(stringResource(R.string.innov_radial_title))
                OutlinedButton(
                    onClick = {
                        onDismiss()
                        onOpenRadialMenu()
                    },
                    modifier = Modifier.minimumInteractiveComponentSize(),
                ) {
                    Text(stringResource(R.string.innov_radial_title))
                }

                HorizontalDivider()
                SectionHeader(stringResource(R.string.innov_study_title))
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    listOf(30, 60, 300).forEach { sec ->
                        FilterChip(
                            selected = poseSeconds == sec,
                            onClick = { poseSeconds = sec },
                            label = { Text(durationFormat.format(poseMeasure(sec))) },
                            modifier = Modifier.minimumInteractiveComponentSize(),
                        )
                    }
                }
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    OutlinedButton(
                        onClick = onPickStudyImages,
                        modifier = Modifier.minimumInteractiveComponentSize(),
                    ) {
                        Text(stringResource(R.string.reference_open))
                    }
                    Button(
                        onClick = {
                            onDismiss()
                            onStartStudy(poseSeconds)
                        },
                        modifier = Modifier.minimumInteractiveComponentSize(),
                    ) {
                        Text(stringResource(R.string.innov_study_start))
                    }
                }

                HorizontalDivider()
                SectionHeader(stringResource(R.string.innov_palette_live))
                FlowRow(
                    modifier = Modifier.selectableGroup(),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    listOf(
                        HarmonyChoice.ZORN to R.string.innov_harmony_zorn,
                        HarmonyChoice.TRIAD to R.string.innov_harmony_triad,
                        HarmonyChoice.COMPLEMENTARY to R.string.innov_harmony_comp,
                        HarmonyChoice.ANALOGOUS to R.string.innov_harmony_analog,
                    ).forEach { (choice, labelId) ->
                        FilterChip(
                            selected = state.selectedHarmony == choice,
                            onClick = { onStateChange(state.copy(selectedHarmony = choice)) },
                            label = { Text(stringResource(labelId)) },
                            modifier = Modifier.minimumInteractiveComponentSize(),
                        )
                    }
                }
                if (swatches.isNotEmpty()) {
                    FlowRow(
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        verticalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        swatches.forEach { argb ->
                            Box(
                                modifier = Modifier
                                    .size(48.dp)
                                    .clip(CircleShape)
                                    .background(Color(argb))
                                    .border(1.dp, MaterialTheme.colorScheme.outline, CircleShape)
                                    .clickable(onClick = { onPickSwatch(argb) })
                                    .semantics {
                                        role = Role.Button
                                        contentDescription = "#${(argb and 0xFFFFFF).toString(16).padStart(6, '0')}"
                                    },
                            )
                        }
                    }
                }
            }
        },
        confirmButton = {
            TextButton(
                onClick = onDismiss,
                modifier = Modifier.minimumInteractiveComponentSize(),
            ) {
                Text(stringResource(android.R.string.ok))
            }
        },
    )
}

@Composable
private fun SectionHeader(title: String) {
    Text(
        text = title,
        style = MaterialTheme.typography.titleSmall.copy(fontWeight = FontWeight.SemiBold),
        modifier = Modifier.semantics { heading() },
    )
}

@Composable
private fun ToggleRow(
    label: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .minimumInteractiveComponentSize()
            .toggleable(
                value = checked,
                role = Role.Switch,
                onValueChange = onCheckedChange,
            )
            .padding(vertical = 4.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween,
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodyMedium,
            modifier = Modifier.weight(1f).padding(end = 8.dp),
        )
        Switch(checked = checked, onCheckedChange = null)
    }
}

internal fun poseMeasure(seconds: Int): Measure =
    if (seconds >= 60 && seconds % 60 == 0) Measure(seconds / 60, MeasureUnit.MINUTE) else Measure(seconds, MeasureUnit.SECOND)

/** Lignes de proportion de la feuille : elles suivent son zoom, sa rotation et le miroir. Affichage seulement. */
@Composable
fun ProportionGridOverlay(
    mode: ProportionGridMode,
    transform: ViewTransform,
    mirror: Boolean,
    canvasW: Int,
    canvasH: Int,
) {
    if (mode == ProportionGridMode.NONE || canvasW <= 0 || canvasH <= 0) return
    Canvas(modifier = Modifier.fillMaxSize()) {
        proportionLines(mode, transform, mirror, canvasW, canvasH, size.width).forEach { (start, end) ->
            drawLine(Color(0x55000000), start, end, strokeWidth = 2.dp.toPx())
            drawLine(Color(0x88FFFFFF), start, end, strokeWidth = 1.dp.toPx())
        }
    }
}

internal fun proportionLines(
    mode: ProportionGridMode,
    transform: ViewTransform,
    mirror: Boolean,
    canvasW: Int,
    canvasH: Int,
    screenW: Float,
): List<Pair<Offset, Offset>> {
    fun toScreen(x: Float, y: Float): Offset {
        val p = transform.canvasToScreen(x, y)
        return Offset(if (mirror) screenW - p.x else p.x, p.y)
    }
    val w = canvasW.toFloat()
    val h = canvasH.toFloat()
    return mode.fractions.flatMap { f ->
        listOf(toScreen(w * f, 0f) to toScreen(w * f, h), toScreen(0f, h * f) to toScreen(w, h * f))
    }
}

/** Secteur de chaque case, null au centre : la place d'une action à l'écran est la direction du geste qui la choisit. */
internal val RADIAL_CELLS: List<List<Int?>> = listOf(
    listOf(5, 6, 7),
    listOf(4, null, 0),
    listOf(3, 2, 1),
)

/** Huit actions autour du centre : un appui sur la case, ou un glissement dans sa direction depuis n'importe où. */
@Composable
fun BlindRadialOverlay(
    sectorLabels: List<String>,
    onSelectSector: (Int) -> Unit,
    onDismiss: () -> Unit,
    modifier: Modifier = Modifier,
) {
    require(sectorLabels.size == 8) { "Le menu radial a huit secteurs" }
    var highlightedSector by remember { mutableIntStateOf(-1) }
    val select = rememberUpdatedState(onSelectSector)
    val dismiss = rememberUpdatedState(onDismiss)
    BackHandler(onBack = onDismiss)
    Box(
        modifier = modifier
            .fillMaxSize()
            .background(Color(0x66000000))
            .pointerInput(Unit) {
                var start = Offset.Zero
                detectDragGestures(
                    onDragStart = { start = it },
                    onDragEnd = {
                        val sector = highlightedSector
                        dismiss.value()
                        if (sector >= 0) select.value(sector)
                    },
                    onDragCancel = { highlightedSector = -1 },
                ) { change, _ ->
                    val d = change.position - start
                    highlightedSector = BlindRadialHitTest.resolveSector(d.x, d.y, deadzonePx = 24.dp.toPx())
                }
            },
        contentAlignment = Alignment.Center,
    ) {
        Surface(shape = RoundedCornerShape(4.dp), modifier = Modifier.padding(16.dp).widthIn(max = 420.dp)) {
            Column(
                modifier = Modifier.padding(12.dp),
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                Text(
                    text = stringResource(R.string.innov_radial_title),
                    style = MaterialTheme.typography.titleMedium,
                    modifier = Modifier.semantics { heading() },
                )
                Text(
                    text = stringResource(R.string.innov_radial_hint),
                    style = MaterialTheme.typography.bodySmall,
                    textAlign = TextAlign.Center,
                )
                RADIAL_CELLS.forEach { row ->
                    Row(
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        row.forEach { sector ->
                            RadialCell(
                                label = sector?.let { sectorLabels[it] },
                                highlighted = sector != null && sector == highlightedSector,
                                onClick = {
                                    onDismiss()
                                    if (sector != null) onSelectSector(sector)
                                },
                                modifier = Modifier.weight(1f),
                            )
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun RadialCell(label: String?, highlighted: Boolean, onClick: () -> Unit, modifier: Modifier = Modifier) {
    val shape = RoundedCornerShape(4.dp)
    val colors = MaterialTheme.colorScheme
    Box(
        modifier = modifier
            .heightIn(min = 64.dp)
            .clip(shape)
            .background(if (highlighted) colors.primary else Color.Transparent)
            .border(1.dp, if (label == null) Color.Transparent else colors.outline, shape)
            .clickable(role = Role.Button, onClick = onClick)
            .padding(4.dp),
        contentAlignment = Alignment.Center,
    ) {
        if (label == null) {
            Icon(Icons.Default.Close, contentDescription = stringResource(R.string.innov_radial_close))
        } else {
            Text(
                text = label,
                style = MaterialTheme.typography.labelLarge,
                color = if (highlighted) colors.onPrimary else colors.onSurface,
                textAlign = TextAlign.Center,
            )
        }
    }
}

/** Avancement d'une séance chronométrée. */
internal data class StudyProgress(val poseIndex: Int, val remainingSec: Int) {
    /** Une seconde de plus ; null quand la dernière pose est finie. */
    fun tick(totalPoses: Int, secondsPerPose: Int): StudyProgress? =
        if (remainingSec > 1) copy(remainingSec = remainingSec - 1) else nextPose(totalPoses, secondsPerPose)

    fun nextPose(totalPoses: Int, secondsPerPose: Int): StudyProgress? =
        if (poseIndex + 1 < totalPoses) StudyProgress(poseIndex + 1, secondsPerPose) else null

    /** Durée lue par TalkBack : début de pose, moitié, puis dix dernières secondes, et non chaque seconde. */
    fun announcedSec(secondsPerPose: Int): Int {
        val half = secondsPerPose / 2
        return when {
            remainingSec <= 10 -> 10
            remainingSec <= half -> half
            else -> secondsPerPose
        }
    }
}

/** Séance de poses minutées. Le décompte reste local : une seconde qui passe ne recompose pas l'écran de dessin. */
@Composable
fun TimedStudy(
    secondsPerPose: Int,
    onEnd: () -> Unit,
    modifier: Modifier = Modifier,
    totalPoses: Int = 5,
    onPose: (Int) -> Unit = {},
) {
    var poseIndex by rememberSaveable { mutableIntStateOf(0) }
    var remainingSec by rememberSaveable { mutableIntStateOf(secondsPerPose) }
    var paused by rememberSaveable { mutableStateOf(false) }
    val end = rememberUpdatedState(onEnd)
    val pose = rememberUpdatedState(onPose)
    LaunchedEffect(poseIndex) { pose.value(poseIndex) }
    fun apply(next: StudyProgress?) {
        if (next == null) {
            end.value()
        } else {
            poseIndex = next.poseIndex
            remainingSec = next.remainingSec
        }
    }
    LaunchedEffect(paused, poseIndex) {
        while (!paused) {
            delay(1000L)
            apply(StudyProgress(poseIndex, remainingSec).tick(totalPoses, secondsPerPose))
        }
    }
    TimedStudyBanner(
        poseIndex = poseIndex,
        totalPoses = totalPoses,
        remainingSec = remainingSec,
        secondsPerPose = secondsPerPose,
        paused = paused,
        onTogglePause = { paused = !paused },
        onNextPose = { apply(StudyProgress(poseIndex, remainingSec).nextPose(totalPoses, secondsPerPose)) },
        onStop = { end.value() },
        modifier = modifier,
    )
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun TimedStudyBanner(
    poseIndex: Int,
    totalPoses: Int,
    remainingSec: Int,
    secondsPerPose: Int,
    paused: Boolean,
    onTogglePause: () -> Unit,
    onNextPose: () -> Unit,
    onStop: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val announced = stringResource(
        R.string.innov_study_pose_progress,
        poseIndex + 1,
        totalPoses,
        StudyProgress(poseIndex, remainingSec).announcedSec(secondsPerPose),
    )
    Surface(modifier = modifier, shape = RoundedCornerShape(4.dp)) {
        FlowRow(
            modifier = Modifier.padding(horizontal = 12.dp, vertical = 6.dp),
            verticalArrangement = Arrangement.Center,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Text(
                text = stringResource(R.string.innov_study_pose_progress, poseIndex + 1, totalPoses, remainingSec),
                style = MaterialTheme.typography.labelLarge,
                fontFamily = FontFamily.Monospace,
                modifier = Modifier
                    .align(Alignment.CenterVertically)
                    .clearAndSetSemantics {
                        contentDescription = announced
                        liveRegion = LiveRegionMode.Polite
                    },
            )
            TextButton(
                onClick = onTogglePause,
                modifier = Modifier.minimumInteractiveComponentSize(),
            ) {
                Text(stringResource(if (paused) R.string.innov_study_resume else R.string.innov_study_pause))
            }
            TextButton(
                onClick = onNextPose,
                modifier = Modifier.minimumInteractiveComponentSize(),
            ) {
                Text(stringResource(R.string.innov_study_next))
            }
            TextButton(
                onClick = onStop,
                modifier = Modifier.minimumInteractiveComponentSize(),
            ) {
                Text(stringResource(R.string.innov_study_stop))
            }
        }
    }
}
