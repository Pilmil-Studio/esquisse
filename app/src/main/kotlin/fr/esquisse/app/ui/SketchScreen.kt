package fr.esquisse.app.ui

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
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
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
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import fr.esquisse.app.canvas.DrawingSurfaceView

private val DefaultSwatches = listOf(
    0xFF1E1E1E.toInt(),
    0xFF2D4A6E.toInt(),
    0xFF8C3B2B.toInt(),
    0xFF3E6B48.toInt(),
    0xFFC78A28.toInt(),
)

/**
 * Écran principal en Mode Carnet : toile plein écran, barre supérieure discrète
 * et deux curseurs verticaux bord gauche (taille et opacité).
 */
@Composable
fun SketchScreen() {
    val context = LocalContext.current
    val view = LocalView.current
    var canUndo by remember { mutableStateOf(false) }
    var canRedo by remember { mutableStateOf(false) }
    var radiusPx by remember { mutableFloatStateOf(16f) }
    var opacity by remember { mutableFloatStateOf(0.95f) }
    var selectedColor by remember { mutableIntStateOf(DefaultSwatches.first()) }
    var selectedTool by remember { mutableIntStateOf(0) } // 0=Crayon, 1=Plume, 2=Pinceau, 3=Gomme

    val surfaceView = remember {
        DrawingSurfaceView(context) { u, r ->
            canUndo = u
            canRedo = r
        }
    }

    DisposableEffect(Unit) {
        onDispose { surfaceView.release() }
    }

    surfaceView.brushRadiusPx = radiusPx
    surfaceView.brushOpacity = opacity
    surfaceView.brushColorArgb = selectedColor
    surfaceView.brushType = selectedTool

    Box(modifier = Modifier.fillMaxSize().background(Color(0xFF262628))) {
        AndroidView(
            factory = { surfaceView },
            modifier = Modifier.fillMaxSize(),
        )

        // Barre supérieure minimaliste
        Surface(
            color = Color(0xCC1E1E20),
            shape = RoundedCornerShape(24.dp),
            modifier = Modifier
                .align(Alignment.TopCenter)
                .statusBarsPadding()
                .padding(top = 10.dp),
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(4.dp),
                modifier = Modifier.padding(horizontal = 12.dp, vertical = 4.dp),
            ) {
                IconButton(onClick = {
                    selectedTool = 0
                    HapticFeedback.click(view)
                }) {
                    Icon(
                        Icons.Default.Edit,
                        contentDescription = "Crayon",
                        tint = if (selectedTool == 0) Color(0xFFFFD580) else Color.White,
                    )
                }
                IconButton(onClick = {
                    selectedTool = 1
                    HapticFeedback.click(view)
                }) {
                    Icon(
                        Icons.Default.Create,
                        contentDescription = "Plume",
                        tint = if (selectedTool == 1) Color(0xFFFFD580) else Color.White,
                    )
                }
                IconButton(onClick = {
                    selectedTool = 2
                    HapticFeedback.click(view)
                }) {
                    Icon(
                        Icons.Default.Brush,
                        contentDescription = "Pinceau",
                        tint = if (selectedTool == 2) Color(0xFFFFD580) else Color.White,
                    )
                }
                IconButton(onClick = {
                    selectedTool = 3
                    HapticFeedback.click(view)
                }) {
                    Icon(
                        Icons.Default.CleaningServices,
                        contentDescription = "Gomme",
                        tint = if (selectedTool == 3) Color(0xFFFFD580) else Color.White,
                    )
                }

                Spacer(modifier = Modifier.width(4.dp))
                DefaultSwatches.forEach { argb ->
                    Box(
                        modifier = Modifier
                            .size(26.dp)
                            .clip(CircleShape)
                            .background(Color(argb))
                            .border(
                                width = if (selectedColor == argb && selectedTool != 3) 2.5.dp else 1.dp,
                                color = if (selectedColor == argb && selectedTool != 3) Color.White else Color.Gray,
                                shape = CircleShape,
                            )
                            .clickable {
                                selectedColor = argb
                                if (selectedTool == 3) selectedTool = 0
                                HapticFeedback.click(view)
                            },
                    )
                }

                Spacer(modifier = Modifier.width(4.dp))
                IconButton(onClick = { surfaceView.undo() }, enabled = canUndo) {
                    Icon(
                        Icons.AutoMirrored.Filled.Undo,
                        contentDescription = "Annuler",
                        tint = if (canUndo) Color.White else Color.Gray,
                    )
                }
                IconButton(onClick = { surfaceView.redo() }, enabled = canRedo) {
                    Icon(
                        Icons.AutoMirrored.Filled.Redo,
                        contentDescription = "Rétablir",
                        tint = if (canRedo) Color.White else Color.Gray,
                    )
                }
            }
        }

        // Curseurs verticaux bord gauche (Taille + Opacité)
        Surface(
            color = Color(0xBB1E1E20),
            shape = RoundedCornerShape(18.dp),
            modifier = Modifier
                .align(Alignment.CenterStart)
                .padding(start = 10.dp),
        ) {
            Column(
                horizontalAlignment = Alignment.CenterHorizontally,
                modifier = Modifier.padding(vertical = 12.dp, horizontal = 8.dp),
            ) {
                Text("${radiusPx.toInt()}", color = Color.White, fontSize = 11.sp)
                Spacer(modifier = Modifier.height(4.dp))
                VerticalTrackSlider(
                    value = radiusPx,
                    valueRange = 2f..48f,
                    stepForHaptic = 4f,
                    onValueChange = { radiusPx = it },
                )
                Spacer(modifier = Modifier.height(14.dp))
                Text("${(opacity * 100).toInt()}%", color = Color.White, fontSize = 11.sp)
                Spacer(modifier = Modifier.height(4.dp))
                VerticalTrackSlider(
                    value = opacity,
                    valueRange = 0.1f..1.0f,
                    stepForHaptic = 0.1f,
                    onValueChange = { opacity = it },
                )
            }
        }
    }
}

@Composable
private fun VerticalTrackSlider(
    value: Float,
    valueRange: ClosedFloatingPointRange<Float>,
    stepForHaptic: Float,
    onValueChange: (Float) -> Unit,
) {
    val view = LocalView.current
    val span = (valueRange.endInclusive - valueRange.start).coerceAtLeast(1e-4f)
    val fraction = ((value - valueRange.start) / span).coerceIn(0f, 1f)
    var lastBucket by remember { mutableIntStateOf(((value - valueRange.start) / stepForHaptic).toInt()) }

    Box(
        modifier = Modifier
            .width(34.dp)
            .height(124.dp)
            .pointerInput(valueRange) {
                detectVerticalDragGestures { change, _ ->
                    change.consume()
                    val f = (1f - (change.position.y / size.height.toFloat())).coerceIn(0f, 1f)
                    val newVal = valueRange.start + f * span
                    val bucket = ((newVal - valueRange.start) / stepForHaptic).toInt()
                    if (bucket != lastBucket) {
                        lastBucket = bucket
                        HapticFeedback.tick(view)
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
                color = Color(0xFFFFD580),
                topLeft = Offset(trackX, size.height - fillH),
                size = Size(trackW, fillH),
                cornerRadius = CornerRadius(trackW * 0.5f, trackW * 0.5f),
            )
            drawCircle(
                color = Color.White,
                radius = 7.dp.toPx(),
                center = Offset(size.width * 0.5f, size.height - fillH),
            )
        }
    }
}
