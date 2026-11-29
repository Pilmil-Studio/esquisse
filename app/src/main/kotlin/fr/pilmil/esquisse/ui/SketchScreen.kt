package fr.pilmil.esquisse.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.Redo
import androidx.compose.material.icons.automirrored.filled.Undo
import androidx.compose.material.icons.filled.Brush
import androidx.compose.material.icons.filled.CleaningServices
import androidx.compose.material.icons.filled.Create
import androidx.compose.material.icons.filled.Edit
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import fr.pilmil.core.designsystem.PilmilSpacing
import fr.pilmil.core.platform.haptic.AndroidHapticFeedback
import fr.pilmil.core.platform.haptic.HapticFeedback
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.canvas.CanvasSurface
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.input.ViewTransform
import kotlinx.coroutines.delay

private val WorkspaceBg = Color(0xFF262628)
private val FloatingSurfaceBg = Color(0xD91E1E20)
private val ActiveAccent = Color(0xFFFFD580)
private val PaperColor = Color(0xFFF7F4EE)

private val BasePalette = listOf(
    0xFF1E1E20.toInt(),
    0xFF2D4A6E.toInt(),
    0xFF8C3B2B.toInt(),
    0xFF3E6B48.toInt(),
    0xFFC78A28.toInt(),
    0xFF6A3D6B.toInt(),
    0xFF2B5B9E.toInt(),
    0xFFF7F4EE.toInt(),
)

/**
 * Interface minimale du mode Carnet (« Studio neutre », specs/design-system.md B) :
 * - espace de travail `#262628` ;
 * - pilule supérieure flottante (Annuler, Rétablir, Crayon/Plume/Pinceau, Gomme, couleur active) ;
 * - deux curseurs verticaux bord gauche (taille en haut, opacité en bas).
 */
@Composable
fun SketchScreen(
    documentDir: String,
    onCanvasCreated: (EsquisseCanvasView?) -> Unit,
) {
    val context = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current
    val haptic: HapticFeedback = remember(context) { AndroidHapticFeedback(context) }

    var canUndo by remember { mutableStateOf(true) }
    var canRedo by remember { mutableStateOf(false) }

    var selectedTool by rememberSaveable { mutableIntStateOf(EsquisseConstants.BRUSH_PENCIL) }
    var radiusPx by rememberSaveable { mutableFloatStateOf(16f) }
    var opacity by rememberSaveable { mutableFloatStateOf(0.95f) }
    var selectedColor by rememberSaveable { mutableIntStateOf(BasePalette.first()) }
    var showColorPopover by remember { mutableStateOf(false) }

    var savedPanX by rememberSaveable { mutableFloatStateOf(0f) }
    var savedPanY by rememberSaveable { mutableFloatStateOf(0f) }
    var savedZoom by rememberSaveable { mutableFloatStateOf(1f) }
    var savedRotation by rememberSaveable { mutableFloatStateOf(0f) }
    var hasSavedTransform by rememberSaveable { mutableStateOf(false) }

    val canvasView = remember(documentDir) {
        EsquisseCanvasView(
            context = context,
            documentDir = documentDir,
            initialTransform = ViewTransform(
                panX = savedPanX,
                panY = savedPanY,
                zoom = savedZoom,
                rotationRad = savedRotation,
            ),
            hasRestoredTransform = hasSavedTransform,
            onHistoryChanged = { u, r ->
                canUndo = u
                canRedo = r
            },
            onHistoryActionConfirmed = {
                haptic.pulseClick()
            },
            onTransformChanged = { t ->
                savedPanX = t.panX
                savedPanY = t.panY
                savedZoom = t.zoom
                savedRotation = t.rotationRad
                hasSavedTransform = true
            },
        )
    }

    canvasView.brushType = selectedTool
    canvasView.brushRadiusPx = radiusPx
    canvasView.brushOpacity = opacity
    canvasView.brushColorArgb = selectedColor

    var isStarted by remember { mutableStateOf(false) }

    DisposableEffect(lifecycleOwner, canvasView) {
        onCanvasCreated(canvasView)
        val observer = LifecycleEventObserver { _, event ->
            when (event) {
                Lifecycle.Event.ON_START -> {
                    isStarted = true
                    canvasView.onHostStart()
                }
                Lifecycle.Event.ON_STOP -> {
                    isStarted = false
                    canvasView.onHostStop()
                }
                else -> Unit
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose {
            lifecycleOwner.lifecycle.removeObserver(observer)
            onCanvasCreated(null)
            canvasView.releaseAll()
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

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(WorkspaceBg),
    ) {
        CanvasSurface(
            view = canvasView,
            modifier = Modifier.fillMaxSize(),
        )

        // Pilule supérieure flottante + popover de palette
        Column(
            horizontalAlignment = Alignment.CenterHorizontally,
            modifier = Modifier
                .align(Alignment.TopCenter)
                .statusBarsPadding()
                .padding(top = 10.dp),
        ) {
            Surface(
                color = FloatingSurfaceBg,
                shape = RoundedCornerShape(24.dp),
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(PilmilSpacing.xs),
                    modifier = Modifier.padding(horizontal = 10.dp, vertical = 4.dp),
                ) {
                    IconButton(
                        onClick = { canvasView.undo() },
                        enabled = canUndo,
                        modifier = Modifier.size(48.dp),
                    ) {
                        Icon(
                            Icons.AutoMirrored.Filled.Undo,
                            contentDescription = stringResource(R.string.action_undo),
                            tint = if (canUndo) PaperColor else Color.Gray,
                        )
                    }
                    IconButton(
                        onClick = { canvasView.redo() },
                        enabled = canRedo,
                        modifier = Modifier.size(48.dp),
                    ) {
                        Icon(
                            Icons.AutoMirrored.Filled.Redo,
                            contentDescription = stringResource(R.string.action_redo),
                            tint = if (canRedo) PaperColor else Color.Gray,
                        )
                    }

                    ToolButton(
                        selected = selectedTool == EsquisseConstants.BRUSH_PENCIL,
                        contentDescription = stringResource(R.string.tool_pencil),
                        onClick = {
                            selectedTool = EsquisseConstants.BRUSH_PENCIL
                            showColorPopover = false
                            haptic.pulseClick()
                        },
                    ) { tint ->
                        Icon(Icons.Default.Edit, contentDescription = null, tint = tint)
                    }

                    ToolButton(
                        selected = selectedTool == EsquisseConstants.BRUSH_PEN,
                        contentDescription = stringResource(R.string.tool_pen),
                        onClick = {
                            selectedTool = EsquisseConstants.BRUSH_PEN
                            showColorPopover = false
                            haptic.pulseClick()
                        },
                    ) { tint ->
                        Icon(Icons.Default.Create, contentDescription = null, tint = tint)
                    }

                    ToolButton(
                        selected = selectedTool == EsquisseConstants.BRUSH_BRUSH,
                        contentDescription = stringResource(R.string.tool_brush),
                        onClick = {
                            selectedTool = EsquisseConstants.BRUSH_BRUSH
                            showColorPopover = false
                            haptic.pulseClick()
                        },
                    ) { tint ->
                        Icon(Icons.Default.Brush, contentDescription = null, tint = tint)
                    }

                    ToolButton(
                        selected = selectedTool == EsquisseConstants.BRUSH_ERASER,
                        contentDescription = stringResource(R.string.tool_eraser),
                        onClick = {
                            selectedTool = EsquisseConstants.BRUSH_ERASER
                            showColorPopover = false
                            haptic.pulseClick()
                        },
                    ) { tint ->
                        Icon(Icons.Default.CleaningServices, contentDescription = null, tint = tint)
                    }

                    val colorDesc = stringResource(R.string.color_swatch)
                    Box(
                        contentAlignment = Alignment.Center,
                        modifier = Modifier
                            .size(48.dp)
                            .clip(CircleShape)
                            .clickable(role = Role.Button) {
                                showColorPopover = !showColorPopover
                                haptic.pulseClick()
                            }
                            .semantics { contentDescription = colorDesc },
                    ) {
                        Box(
                            modifier = Modifier
                                .size(28.dp)
                                .clip(CircleShape)
                                .background(Color(selectedColor))
                                .border(
                                    width = if (showColorPopover) 2.5.dp else 1.5.dp,
                                    color = if (showColorPopover) ActiveAccent else PaperColor,
                                    shape = CircleShape,
                                ),
                        )
                    }
                }
            }

            if (showColorPopover) {
                Spacer(modifier = Modifier.height(PilmilSpacing.sm))
                Surface(
                    color = FloatingSurfaceBg,
                    shape = RoundedCornerShape(20.dp),
                ) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(2.dp),
                        modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp),
                    ) {
                        BasePalette.forEach { argb ->
                            val isSelected = selectedColor == argb &&
                                selectedTool != EsquisseConstants.BRUSH_ERASER
                            Box(
                                contentAlignment = Alignment.Center,
                                modifier = Modifier
                                    .size(48.dp)
                                    .clip(CircleShape)
                                    .clickable {
                                        selectedColor = argb
                                        if (selectedTool == EsquisseConstants.BRUSH_ERASER) {
                                            selectedTool = EsquisseConstants.BRUSH_PENCIL
                                        }
                                        showColorPopover = false
                                        haptic.pulseClick()
                                    },
                            ) {
                                Box(
                                    modifier = Modifier
                                        .size(28.dp)
                                        .clip(CircleShape)
                                        .background(Color(argb))
                                        .border(
                                            width = if (isSelected) 2.5.dp else 1.dp,
                                            color = if (isSelected) ActiveAccent else Color.Gray,
                                            shape = CircleShape,
                                        ),
                                )
                            }
                        }
                    }
                }
            }
        }

        // Deux curseurs verticaux bord gauche : taille en haut, opacité en bas
        Surface(
            color = FloatingSurfaceBg,
            shape = RoundedCornerShape(18.dp),
            modifier = Modifier
                .align(Alignment.CenterStart)
                .padding(start = 10.dp),
        ) {
            Column(
                horizontalAlignment = Alignment.CenterHorizontally,
                modifier = Modifier.padding(vertical = 12.dp, horizontal = 4.dp),
            ) {
                Text("${radiusPx.toInt()}", color = PaperColor, fontSize = 11.sp)
                Spacer(modifier = Modifier.height(4.dp))
                VerticalTrackSlider(
                    value = radiusPx,
                    valueRange = 2f..64f,
                    stepForHaptic = 4f,
                    label = stringResource(R.string.slider_size),
                    haptic = haptic,
                    onValueChange = { radiusPx = it },
                )
                Spacer(modifier = Modifier.height(14.dp))
                Text("${(opacity * 100).toInt()}%", color = PaperColor, fontSize = 11.sp)
                Spacer(modifier = Modifier.height(4.dp))
                VerticalTrackSlider(
                    value = opacity,
                    valueRange = 0.1f..1.0f,
                    stepForHaptic = 0.1f,
                    label = stringResource(R.string.slider_opacity),
                    haptic = haptic,
                    onValueChange = { opacity = it },
                )
            }
        }
    }
}

@Composable
private fun ToolButton(
    selected: Boolean,
    contentDescription: String,
    onClick: () -> Unit,
    icon: @Composable (tint: Color) -> Unit,
) {
    IconButton(
        onClick = onClick,
        modifier = Modifier
            .size(48.dp)
            .semantics { this.contentDescription = contentDescription },
    ) {
        icon(if (selected) ActiveAccent else PaperColor)
    }
}

@Composable
private fun VerticalTrackSlider(
    value: Float,
    valueRange: ClosedFloatingPointRange<Float>,
    stepForHaptic: Float,
    label: String,
    haptic: HapticFeedback,
    onValueChange: (Float) -> Unit,
) {
    val span = (valueRange.endInclusive - valueRange.start).coerceAtLeast(1e-4f)
    val fraction = ((value - valueRange.start) / span).coerceIn(0f, 1f)
    var lastBucket by remember {
        mutableIntStateOf(((value - valueRange.start) / stepForHaptic).toInt())
    }

    Box(
        modifier = Modifier
            .width(48.dp)
            .height(132.dp)
            .semantics { contentDescription = label }
            .pointerInput(valueRange) {
                detectVerticalDragGestures { change, _ ->
                    change.consume()
                    val f = (1f - (change.position.y / size.height.toFloat())).coerceIn(0f, 1f)
                    val newVal = valueRange.start + f * span
                    val bucket = ((newVal - valueRange.start) / stepForHaptic).toInt()
                    if (bucket != lastBucket) {
                        lastBucket = bucket
                        haptic.pulseClick()
                    }
                    onValueChange(newVal)
                }
            },
        contentAlignment = Alignment.Center,
    ) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val trackW = 6.dp.toPx()
            val trackX = (size.width - trackW) * 0.5f
            val fillH = size.height * fraction
            drawRoundRect(
                color = Color(0x55FFFFFF),
                topLeft = Offset(trackX, 0f),
                size = Size(trackW, size.height),
                cornerRadius = CornerRadius(trackW * 0.5f, trackW * 0.5f),
            )
            drawRoundRect(
                color = ActiveAccent,
                topLeft = Offset(trackX, size.height - fillH),
                size = Size(trackW, fillH),
                cornerRadius = CornerRadius(trackW * 0.5f, trackW * 0.5f),
            )
            drawCircle(
                color = PaperColor,
                radius = 7.dp.toPx(),
                center = Offset(size.width * 0.5f, size.height - fillH),
            )
        }
    }
}
