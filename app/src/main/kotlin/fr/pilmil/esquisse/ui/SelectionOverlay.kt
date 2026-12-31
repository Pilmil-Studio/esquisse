package fr.pilmil.esquisse.ui

import android.provider.Settings
import androidx.compose.material3.LocalTextStyle
import androidx.compose.ui.text.style.Hyphens
import androidx.compose.ui.text.style.LineBreak
import androidx.compose.ui.unit.em
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Delete
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.PathOperation
import androidx.compose.ui.graphics.asAndroidPath
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.SelectionAutoAction
import fr.pilmil.esquisse.atelier.SelectionController
import fr.pilmil.esquisse.atelier.SelectionMode
import fr.pilmil.esquisse.atelier.SelectionShape
import fr.pilmil.esquisse.engine.EngineExtras
import fr.pilmil.esquisse.input.ViewTransform
import kotlin.math.roundToInt

/** Vrai si l'utilisateur a réduit ou coupé les animations du système : les fourmis s'arrêtent alors. */
private fun animationsReduced(context: android.content.Context): Boolean =
    Settings.Global.getFloat(context.contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 1f) == 0f

/**
 * Surimpression de la sélection (hors document), projetée par [ViewTransform] comme les autres surimpressions :
 * - contour du lasso en cours de tracé ;
 * - fourmis animées sur les polygones retenus (immobiles si les animations sont réduites) ;
 * - pendant une transformation : cadre, poignées de redimensionnement et de rotation.
 * [mirror] = miroir de vue (le dessin Compose doit suivre la surface).
 */
@Composable
fun SelectionOverlay(
    controller: SelectionController,
    transform: ViewTransform,
    mirror: Boolean,
    canvasW: Int,
    canvasH: Int,
    fillPreviewColorArgb: Int? = null,
) {
    val context = LocalContext.current
    var boxSize by remember { mutableStateOf(IntSize.Zero) }
    val reduced = remember { animationsReduced(context) }
    // Lecture des versions : l'aperçu se redessine quand le modèle, le tracé ou la transformation changent.
    val modelVersion = controller.modelVersion
    val lassoVersion = controller.lasso.version
    val transformVersion = controller.transformVersion
    val gesture = controller.transform

    val canvasToScreen = remember(transform, mirror, boxSize.width) {
        FloatArray(9).also { transform.writeCanvasToScreenMatrix(it, if (mirror) boxSize.width.toFloat() else null) }
    }
    fun project(x: Float, y: Float): Offset = Offset(
        canvasToScreen[0] * x + canvasToScreen[1] * y + canvasToScreen[2],
        canvasToScreen[3] * x + canvasToScreen[4] * y + canvasToScreen[5],
    )

    // La baguette magique garde son contour dans le moteur : seule sa boîte est connue ici, on ne montre qu'elle.
    val exact = controller.exactContour
    val expandPx = controller.expandPx
    val bounds = controller.bounds

    // Contour retenu, en pixels de toile, dilaté ou contracté comme dans le moteur.
    val selectionSupport = remember(controller, modelVersion, exact, expandPx, bounds) {
        val model = controller.model
        when {
            !model.hasSelection -> null
            !exact -> bounds?.let { b -> Path().apply { addRect(Rect(b.x, b.y, b.x + b.width, b.y + b.height)) } }
            else -> {
                var support = Path()
                for (polygon in model.polygons) {
                    val contour = Path().apply {
                        moveTo(polygon.xy[0], polygon.xy[1])
                        for (i in 1 until polygon.pointCount) lineTo(polygon.xy[i * 2], polygon.xy[i * 2 + 1])
                        close()
                    }
                    val operation = if (polygon.subtract) PathOperation.Difference else PathOperation.Union
                    support = Path.combine(operation, support, contour)
                }
                support.grownBy(expandPx)
            }
        }
    }

    fun canvasOutline(): Path = Path().apply {
        val a = project(0f, 0f)
        val b = project(canvasW.toFloat(), 0f)
        val c = project(canvasW.toFloat(), canvasH.toFloat())
        val d = project(0f, canvasH.toFloat())
        moveTo(a.x, a.y)
        lineTo(b.x, b.y)
        lineTo(c.x, c.y)
        lineTo(d.x, d.y)
        close()
    }

    fun toScreen(support: Path): Path = Path().apply {
        addPath(support)
        val matrix = android.graphics.Matrix()
        if (gesture != null) {
            val affine = FloatArray(6).also(gesture::writeMatrix)
            matrix.setValues(floatArrayOf(affine[0], affine[2], affine[4], affine[1], affine[3], affine[5], 0f, 0f, 1f))
            asAndroidPath().transform(matrix)
        }
        matrix.setValues(canvasToScreen)
        asAndroidPath().transform(matrix)
    }

    val antsPath = remember(selectionSupport, canvasToScreen, canvasW, canvasH, gesture == null) {
        Path().apply {
            if (gesture == null && controller.model.hasSelection) {
                // Sélection inversée : le contour de la toile borde aussi la zone retenue.
                if (controller.model.inverted) addPath(canvasOutline())
                selectionSupport?.let { addPath(toScreen(it)) }
            }
        }
    }

    val phaseState = if (reduced) {
        null
    } else {
        rememberInfiniteTransition(label = "ants").animateFloat(
            initialValue = 0f,
            targetValue = 2f,
            animationSpec = infiniteRepeatable(tween(900, easing = LinearEasing), RepeatMode.Restart),
            label = "antsPhase",
        )
    }

    Box(modifier = Modifier.fillMaxSize().onSizeChanged { boxSize = it }) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            // Lectures forcées pour que le dessin dépende des versions.
            if (modelVersion < 0 || lassoVersion < 0 || transformVersion < 0) return@Canvas
            val dash = 8.dp.toPx()
            val phase = (phaseState?.value ?: 0f) * dash
            drawAnts(antsPath, dash, phase)

            val lasso = controller.lasso
            if (lasso.count > 1) {
                val path = Path()
                for (i in 0 until lasso.count) {
                    val p = project(lasso.x(i), lasso.y(i))
                    if (i == 0) path.moveTo(p.x, p.y) else path.lineTo(p.x, p.y)
                }
                val previewFill = when (controller.autoAction) {
                    SelectionAutoAction.FILL -> fillPreviewColorArgb?.let { Color(it).copy(alpha = 0.35f) }
                    SelectionAutoAction.ERASE -> EsquisseColors.StudioDanger.copy(alpha = 0.30f)
                    SelectionAutoAction.SELECT -> null
                }
                if (previewFill != null && lasso.count > 2) {
                    val closed = Path().apply {
                        addPath(path)
                        close()
                    }
                    drawPath(closed, previewFill)
                }
                // Fermeture indiquée par le trait pointillé vers le point de départ.
                if (controller.autoAction == SelectionAutoAction.FILL && fillPreviewColorArgb != null) {
                    drawPath(path, Color(fillPreviewColorArgb), style = Stroke(width = 2.dp.toPx()))
                } else {
                    drawAnts(path, dash, 0f)
                }
                val first = project(lasso.x(0), lasso.y(0))
                val last = project(lasso.x(lasso.count - 1), lasso.y(lasso.count - 1))
                drawLine(Color(0x99FFFFFF), last, first, strokeWidth = 1.dp.toPx())
            }

            if (gesture != null) {
                if (controller.meshMode) {
                    val pts = controller.meshPoints
                    val gridPath = Path()
                    for (r in 0 until 3) {
                        for (c in 0 until 3) {
                            val idx = (r * 3 + c) * 2
                            val p = project(pts[idx], pts[idx + 1])
                            if (c == 0) gridPath.moveTo(p.x, p.y) else gridPath.lineTo(p.x, p.y)
                        }
                    }
                    for (c in 0 until 3) {
                        for (r in 0 until 3) {
                            val idx = (r * 3 + c) * 2
                            val p = project(pts[idx], pts[idx + 1])
                            if (r == 0) gridPath.moveTo(p.x, p.y) else gridPath.lineTo(p.x, p.y)
                        }
                    }
                    drawPath(gridPath, Color(0xAA000000), style = Stroke(3.5.dp.toPx()))
                    drawPath(
                        gridPath,
                        if (controller.puppetMode) EsquisseColors.StudioAccent.copy(alpha = 0.55f) else EsquisseColors.StudioAccent,
                        style = Stroke(2.dp.toPx()),
                    )
                    if (controller.puppetMode) {
                        val selectedId = controller.selectedPuppetPinId
                        for (pin in controller.puppetPins) {
                            val srcP = project(pin.srcX, pin.srcY)
                            val dstP = project(pin.dstX, pin.dstY)
                            if (pin.srcX != pin.dstX || pin.srcY != pin.dstY) {
                                drawCircle(Color.White.copy(alpha = 0.8f), 3.dp.toPx(), srcP)
                                drawLine(EsquisseColors.StudioAccent, srcP, dstP, strokeWidth = 1.5.dp.toPx())
                            }
                            val selected = pin.id == selectedId
                            val r = if (selected) 10.dp.toPx() else 7.dp.toPx()
                            if (selected) {
                                drawCircle(Color.White, r + 4.dp.toPx(), dstP, style = Stroke(2.dp.toPx()))
                                drawCircle(EsquisseColors.StudioAccent, r, dstP)
                                drawCircle(Color.White, r, dstP, style = Stroke(2.dp.toPx()))
                            } else {
                                drawHandle(dstP, r)
                            }
                        }
                    } else {
                        val indices = if (controller.quadMode) intArrayOf(0, 2, 6, 8) else intArrayOf(0, 1, 2, 3, 4, 5, 6, 7, 8)
                        for (i in indices) {
                            drawHandle(project(pts[2 * i], pts[2 * i + 1]), 8.dp.toPx())
                        }
                    }
                } else {
                    val corners = FloatArray(8)
                    gesture.writeCorners(corners)
                    val quad = Path()
                    for (i in 0 until 4) {
                        val p = project(corners[2 * i], corners[2 * i + 1])
                        if (i == 0) quad.moveTo(p.x, p.y) else quad.lineTo(p.x, p.y)
                    }
                    quad.close()
                    drawPath(quad, Color(0xAA000000), style = Stroke(3.5.dp.toPx()))
                    drawPath(quad, EsquisseColors.StudioAccent, style = Stroke(2.dp.toPx()))

                    val rot = FloatArray(2)
                    gesture.writeRotationHandle(controller.rotationOffset(transform.zoom), rot)
                    val top = project((corners[0] + corners[2]) * 0.5f, (corners[1] + corners[3]) * 0.5f)
                    val rotP = project(rot[0], rot[1])
                    drawLine(EsquisseColors.StudioAccent, top, rotP, strokeWidth = 2.dp.toPx())
                    drawHandle(rotP, 9.dp.toPx())
                    val edges = FloatArray(8)
                    gesture.writeEdges(corners, edges)
                    // À faible zoom, réduire les repères visuels et garder leurs zones tactiles de 48 dp.
                    val side = minOf(
                        Offset(corners[2] - corners[0], corners[3] - corners[1]).getDistance(),
                        Offset(corners[4] - corners[2], corners[5] - corners[3]).getDistance(),
                    ) * transform.zoom
                    val radius = minOf(8.dp.toPx(), side / 5f).coerceAtLeast(1.dp.toPx())
                    for (i in 0 until 4) {
                        drawHandle(project(corners[2 * i], corners[2 * i + 1]), radius)
                        drawHandle(project(edges[2 * i], edges[2 * i + 1]), radius * 0.75f)
                    }
                }
            }
        }
    }
}

/** Contour dilaté ([px] positif) ou contracté, comme `selectionExpand` dans le moteur. */
private fun Path.grownBy(px: Float): Path {
    if (px == 0f || isEmpty) return this
    val pen = android.graphics.Paint().apply {
        style = android.graphics.Paint.Style.STROKE
        strokeJoin = android.graphics.Paint.Join.ROUND
        strokeWidth = 2f * kotlin.math.abs(px)
    }
    val band = Path().also { pen.getFillPath(asAndroidPath(), it.asAndroidPath()) }
    return Path.combine(if (px > 0f) PathOperation.Union else PathOperation.Difference, this, band)
}

/** Fourmis : un trait sombre continu sous un trait clair pointillé qu'on fait glisser avec [phase]. */
private fun DrawScope.drawAnts(path: Path, dash: Float, phase: Float) {
    drawPath(path, Color(0xCC000000), style = Stroke(2.5.dp.toPx()))
    drawPath(
        path,
        Color.White,
        style = Stroke(2.dp.toPx(), pathEffect = PathEffect.dashPathEffect(floatArrayOf(dash, dash), phase)),
    )
}

private fun DrawScope.drawHandle(center: Offset, radius: Float) {
    drawCircle(Color.White, radius, center)
    drawCircle(EsquisseColors.StudioAccent, radius, center, style = Stroke(2.dp.toPx()))
}

// ---------------------------------------------------------------------------------------------------------------
// Barres d'actions
// ---------------------------------------------------------------------------------------------------------------

/** Nombre de boutons par rangée : moins sur un écran étroit ou avec de grands caractères, pour garder les libellés lisibles. */
internal fun selectionBarColumns(widthDp: Int, fontScale: Float): Int {
    val usable = minOf(widthDp - 36, 548)
    return (usable / (76f * fontScale.coerceAtLeast(1f))).toInt().coerceIn(2, 6)
}

/** Barre flottante du mode Sélection : forme, mode, lasso direct, actions sur la zone, contour, Terminer. */
@Composable
fun SelectionBar(controller: SelectionController, modifier: Modifier = Modifier) {
    // Lecture de la version : Effacer et Couper s'activent quand une sélection existe.
    val hasSelection = controller.modelVersion >= 0 && controller.model.hasSelection
    val mode = controller.mode
    val autoAction = controller.autoAction
    var showSaved by remember { mutableStateOf(false) }
    if (showSaved) {
        var name by remember { mutableStateOf("") }
        androidx.compose.material3.AlertDialog(
            onDismissRequest = { showSaved = false },
            shape = RoundedCornerShape(4.dp),
            tonalElevation = 0.dp,
            title = { Text(stringResource(R.string.named_selections)) },
            text = {
                Column(Modifier.verticalScroll(rememberScrollState())) {
                    controller.savedSelectionNames.forEach { saved ->
                        androidx.compose.material3.TextButton(onClick = {
                            controller.recallSelection(saved)
                            showSaved = false
                        }) { Text(saved) }
                    }
                    if (hasSelection) {
                        androidx.compose.material3.TextField(
                            value = name, onValueChange = { name = it.take(20) }, singleLine = true,
                        )
                    }
                }
            },
            confirmButton = {
                androidx.compose.material3.TextButton(enabled = hasSelection && name.isNotBlank(), onClick = {
                    controller.saveSelection(name)
                    showSaved = false
                }) { Text(stringResource(R.string.action_save)) }
            },
            dismissButton = {
                androidx.compose.material3.TextButton(onClick = { showSaved = false }) {
                    Text(stringResource(R.string.action_cancel))
                }
            },
        )
    }
    FloatingBar(modifier) {
        SelectionStatus(controller, hasSelection)
        if (controller.shape == SelectionShape.WAND) WandToleranceSlider(controller)
        SelectionControls {
            BarButton(Icons.Default.Check, stringResource(R.string.named_selections)) {
                controller.loadSavedSelections()
                showSaved = true
            }
            val (shapeIcon, shapeLabel) = when (controller.shape) {
                SelectionShape.LASSO -> Icons.Default.Gesture to R.string.sel_shape_lasso
                SelectionShape.RECT -> Icons.Default.CropSquare to R.string.sel_shape_rect
                SelectionShape.ELLIPSE -> Icons.Default.RadioButtonUnchecked to R.string.sel_shape_ellipse
                SelectionShape.WAND -> Icons.Default.AutoFixHigh to R.string.sel_shape_wand
            }
            BarButton(
                shapeIcon,
                stringResource(shapeLabel),
                description = stringResource(R.string.sel_shape_cd),
                state = stringResource(shapeLabel),
                highlighted = controller.shape != SelectionShape.LASSO,
            ) { controller.cycleShape() }
            val (modeIcon, modeLabel) = when (mode) {
                SelectionMode.NEW -> Icons.Default.Gesture to R.string.sel_mode_new
                SelectionMode.ADD -> Icons.Default.Add to R.string.sel_mode_add
                SelectionMode.SUBTRACT -> Icons.Default.Remove to R.string.sel_mode_sub
            }
            BarButton(
                modeIcon,
                stringResource(modeLabel),
                description = stringResource(R.string.sel_mode_cd),
                state = stringResource(modeLabel),
                highlighted = mode != SelectionMode.NEW,
            ) { controller.cycleMode() }
            BarButton(
                Icons.Default.FormatColorFill,
                stringResource(R.string.sel_lasso_fill),
                description = stringResource(R.string.sel_lasso_fill_cd),
                state = stringResource(if (autoAction == SelectionAutoAction.FILL) R.string.state_on else R.string.state_off),
                highlighted = autoAction == SelectionAutoAction.FILL,
            ) { controller.toggleAutoAction(SelectionAutoAction.FILL) }
            BarButton(
                Icons.Default.AutoFixNormal,
                stringResource(R.string.sel_lasso_erase),
                description = stringResource(R.string.sel_lasso_erase_cd),
                state = stringResource(if (autoAction == SelectionAutoAction.ERASE) R.string.state_on else R.string.state_off),
                highlighted = autoAction == SelectionAutoAction.ERASE,
            ) { controller.toggleAutoAction(SelectionAutoAction.ERASE) }
            BarButton(Icons.Default.SelectAll, stringResource(R.string.sel_all)) { controller.selectAll() }
            BarButton(Icons.Default.InvertColors, stringResource(R.string.sel_invert)) { controller.invert() }
            BarButton(Icons.Default.Deselect, stringResource(R.string.sel_clear), enabled = hasSelection) {
                controller.clear()
            }
            BarButton(Icons.Default.OpenWith, stringResource(R.string.sel_transform)) { controller.beginTransform() }
            BarButton(
                Icons.Default.ContentCopy, stringResource(R.string.sel_copy),
                description = stringResource(R.string.sel_copy_cd),
            ) { controller.toNewLayer(cut = false) }
            BarButton(
                Icons.Default.ContentCut, stringResource(R.string.sel_cut),
                description = stringResource(R.string.sel_cut_cd), enabled = hasSelection,
            ) { controller.toNewLayer(cut = true) }
            BarButton(Icons.Default.Layers, stringResource(R.string.sel_create_layer_mask), enabled = hasSelection) {
                controller.createLayerMask()
            }
            BarButton(Icons.Default.Delete, stringResource(R.string.sel_erase), enabled = hasSelection) {
                controller.erase()
            }
            BarButton(
                Icons.Default.BlurOn,
                stringResource(R.string.sel_feather),
                state = stringResource(R.string.palette_size_value_px, controller.featherPx.roundToInt()),
                highlighted = controller.featherPx > 0f,
                enabled = hasSelection,
            ) {
                val next = when {
                    controller.featherPx < 1f -> 8f
                    controller.featherPx < 15f -> 20f
                    else -> 0f
                }
                controller.setSelectionFeather(next)
            }
            BarButton(
                Icons.Default.Add, stringResource(R.string.sel_expand),
                description = stringResource(R.string.sel_expand_cd),
                enabled = hasSelection && controller.expandPx < EngineExtras.SELECTION_EXPAND_MAX_PX,
            ) { controller.expandSelection(EngineExtras.SELECTION_EXPAND_STEP_PX) }
            BarButton(
                Icons.Default.Remove, stringResource(R.string.sel_contract),
                description = stringResource(R.string.sel_contract_cd),
                enabled = hasSelection && controller.expandPx > -EngineExtras.SELECTION_EXPAND_MAX_PX,
            ) { controller.expandSelection(-EngineExtras.SELECTION_EXPAND_STEP_PX) }
            BarButton(Icons.Default.Check, stringResource(R.string.sel_done), highlighted = true) { controller.finish() }
        }
    }
}

/** Taille et dilatation de la sélection ; avec la baguette magique, ce que le lasso direct ne peut pas faire et l'issue. */
@Composable
private fun SelectionStatus(controller: SelectionController, hasSelection: Boolean) {
    if (!hasSelection) return
    val bounds = controller.bounds
    val expand = controller.expandPx.roundToInt()
    val parts = listOfNotNull(
        bounds?.let { stringResource(R.string.sel_bounds, it.width.roundToInt(), it.height.roundToInt()) },
        when {
            expand > 0 -> stringResource(R.string.sel_expanded_by, expand)
            expand < 0 -> stringResource(R.string.sel_contracted_by, -expand)
            else -> null
        },
    )
    Column(modifier = Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 2.dp)) {
        if (parts.isNotEmpty()) {
            Text(parts.joinToString(" · "), color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp)
        }
        if (!controller.exactContour) {
            val refused = controller.autoAction != SelectionAutoAction.SELECT
            Text(
                stringResource(if (refused) R.string.sel_wand_lasso_refused else R.string.sel_wand_box_only),
                color = if (refused) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight,
                fontSize = 12.sp,
                modifier = if (refused) Modifier.semantics { liveRegion = LiveRegionMode.Polite } else Modifier,
            )
            if (refused) {
                AtelierChip(stringResource(R.string.sel_clear), false) { controller.clear() }
            }
        }
    }
}

/** Écart de couleur toléré par la baguette ; il vaut pour le prochain appui. */
@Composable
private fun WandToleranceSlider(controller: SelectionController) {
    val label = stringResource(R.string.sel_wand_tolerance)
    val valueText = stringResource(R.string.palette_opacity_value_pct, (controller.wandTolerance * 100).roundToInt())
    Column(modifier = Modifier.fillMaxWidth().padding(horizontal = 8.dp)) {
        Row(modifier = Modifier.fillMaxWidth()) {
            Text(label, color = EsquisseColors.StudioPaperDefault, fontSize = 12.sp, modifier = Modifier.weight(1f))
            Text(valueText, color = EsquisseColors.StudioAccent, fontSize = 12.sp)
        }
        Slider(
            value = controller.wandTolerance,
            onValueChange = { controller.updateWandTolerance(it) },
            colors = studioSliderColors(),
            modifier = Modifier.semantics {
                contentDescription = label
                stateDescription = valueText
            },
        )
    }
}

/** Barre flottante de la transformation : Miroir horizontal, Miroir vertical, Annuler, Valider. */
@Composable
fun TransformBar(controller: SelectionController, modifier: Modifier = Modifier) {
    val haptic = LocalHapticFeedback.current
    FloatingBar(modifier) {
        SelectionControls {
            BarButton(
                Icons.Default.SwapHoriz, stringResource(R.string.xf_mirror_h),
                description = stringResource(R.string.xf_mirror_h_cd),
            ) { controller.mirrorHorizontal() }
            BarButton(
                Icons.Default.SwapVert, stringResource(R.string.xf_mirror_v),
                description = stringResource(R.string.xf_mirror_v_cd),
            ) { controller.mirrorVertical() }
            BarButton(
                Icons.Default.CropSquare,
                stringResource(R.string.xf_quad),
                highlighted = controller.quadMode,
            ) { controller.toggleQuadMode() }
            BarButton(
                Icons.Default.GridOn,
                stringResource(R.string.xf_mesh),
                highlighted = controller.meshMode && !controller.quadMode && !controller.puppetMode,
                description = stringResource(R.string.xf_mesh_cd),
            ) { controller.toggleMeshMode() }
            BarButton(
                Icons.Default.CenterFocusStrong,
                stringResource(R.string.puppet_warp_toggle),
                highlighted = controller.puppetMode,
                description = stringResource(R.string.puppet_warp_toggle),
            ) {
                haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                controller.togglePuppetMode()
            }
            BarButton(Icons.Default.Close, stringResource(R.string.action_cancel)) { controller.cancelTransform() }
            BarButton(Icons.Default.Check, stringResource(R.string.xf_apply), highlighted = true) {
                controller.commitTransform()
            }
        }
        if (controller.puppetMode) {
            PuppetWarpControls(controller)
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun PuppetWarpControls(controller: SelectionController) {
    val pins = controller.puppetPins
    val selectedId = controller.selectedPuppetPinId
    val selectedIndex = pins.indexOfFirst { it.id == selectedId }
    val stepPx = 10f
    HorizontalDivider(thickness = 1.dp, color = EsquisseColors.StudioBorder)
    Column(
        verticalArrangement = Arrangement.spacedBy(4.dp),
        modifier = Modifier.fillMaxWidth().padding(horizontal = 4.dp, vertical = 4.dp),
    ) {
        Text(
            text = if (pins.isEmpty()) {
                stringResource(R.string.puppet_warp_empty)
            } else {
                stringResource(R.string.puppet_warp_pin_cd, (selectedIndex + 1).coerceAtLeast(1), pins.size)
            },
            color = EsquisseColors.StudioPaperDefault,
            fontFamily = FontFamily.Monospace,
            fontSize = 11.sp,
            modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite },
        )
        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(4.dp),
            verticalArrangement = Arrangement.spacedBy(4.dp),
            modifier = Modifier.fillMaxWidth(),
        ) {
            val canNudge = selectedIndex >= 0
            PuppetStepButton("←", stringResource(R.string.puppet_warp_nudge_left), canNudge) {
                controller.nudgeSelectedPuppetPin(-stepPx, 0f)
            }
            PuppetStepButton("↑", stringResource(R.string.puppet_warp_nudge_up), canNudge) {
                controller.nudgeSelectedPuppetPin(0f, -stepPx)
            }
            PuppetStepButton("↓", stringResource(R.string.puppet_warp_nudge_down), canNudge) {
                controller.nudgeSelectedPuppetPin(0f, stepPx)
            }
            PuppetStepButton("→", stringResource(R.string.puppet_warp_nudge_right), canNudge) {
                controller.nudgeSelectedPuppetPin(stepPx, 0f)
            }
            AtelierChip(
                stringResource(R.string.puppet_warp_remove_pin),
                false,
                enabled = canNudge,
                onClick = { controller.removeSelectedPuppetPin() },
            )
            AtelierChip(
                stringResource(R.string.puppet_warp_reset),
                false,
                enabled = pins.isNotEmpty(),
                onClick = { controller.resetPuppetPins() },
            )
        }
    }
}

@Composable
private fun PuppetStepButton(
    glyph: String,
    description: String,
    enabled: Boolean,
    onClick: () -> Unit,
) {
    val haptic = LocalHapticFeedback.current
    val borderColor = if (enabled) EsquisseColors.StudioBorder else EsquisseColors.StudioBorder.copy(alpha = 0.4f)
    val contentColor = if (enabled) EsquisseColors.StudioPaperDefault else EsquisseColors.StudioDimmed
    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .size(48.dp)
            .clip(RoundedCornerShape(4.dp))
            .border(1.dp, borderColor, RoundedCornerShape(4.dp))
            .clickable(enabled = enabled, role = Role.Button) {
                haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
                onClick()
            }
            .clearAndSetSemantics { contentDescription = description },
    ) {
        Text(
            text = glyph,
            color = contentColor,
            fontFamily = FontFamily.Monospace,
            fontSize = 16.sp,
        )
    }
}

@Composable
private fun FloatingBar(modifier: Modifier, content: @Composable () -> Unit) {
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        tonalElevation = 0.dp,
        shadowElevation = 0.dp,
        shape = RoundedCornerShape(4.dp),
        modifier = modifier
            .widthIn(max = 560.dp)
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(4.dp)),
    ) {
        val maxHeight = (LocalConfiguration.current.screenHeightDp * 0.45f).dp
        Column(
            verticalArrangement = Arrangement.spacedBy(2.dp),
            modifier = Modifier.heightIn(max = maxHeight).verticalScroll(rememberScrollState()).padding(6.dp),
        ) {
            content()
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun SelectionControls(content: @Composable RowScope.() -> Unit) {
    val columns = selectionBarColumns(LocalConfiguration.current.screenWidthDp, LocalDensity.current.fontScale)
    FlowRow(
        maxItemsInEachRow = columns,
        horizontalArrangement = Arrangement.spacedBy(4.dp),
        verticalArrangement = Arrangement.spacedBy(2.dp),
        modifier = Modifier.fillMaxWidth(),
    ) { content() }
}

/** Bouton de barre : icône et libellé court, zone tactile d'au moins 48 dp. */
@Composable
private fun RowScope.BarButton(
    icon: ImageVector,
    label: String,
    description: String = label,
    highlighted: Boolean = false,
    enabled: Boolean = true,
    state: String? = null,
    onClick: () -> Unit,
) {
    val tint = when {
        !enabled -> Color(0x55FFFFFF)
        highlighted -> EsquisseColors.StudioAccent
        else -> EsquisseColors.StudioPaperDefault
    }
    Column(
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.Center,
        modifier = Modifier
            .weight(1f)
            .heightIn(min = 52.dp)
            .clip(RoundedCornerShape(12.dp))
            .clickable(enabled = enabled, role = Role.Button, onClick = onClick)
            .clearAndSetSemantics {
                contentDescription = description
                if (state != null) stateDescription = state
            }
            .padding(horizontal = 2.dp, vertical = 4.dp),
    ) {
        Icon(imageVector = icon, contentDescription = null, tint = tint, modifier = Modifier.size(22.dp))
        Text(
            text = label,
            color = tint,
            fontSize = 11.sp,
            lineHeight = 1.2.em,
            maxLines = 3,
            overflow = TextOverflow.Ellipsis,
            textAlign = TextAlign.Center,
            // Un libellé long se coupe au trait d'union plutôt que de finir en points de suspension.
            style = LocalTextStyle.current.copy(hyphens = Hyphens.Auto, lineBreak = LineBreak.Paragraph),
        )
    }
}

/**
 * Badge « Dans la sélection » près de la pilule : rappelle que les traits, la gomme, l'estompe et le remplissage sont
 * limités à la sélection ; la croix la désélectionne.
 */
@Composable
fun SelectionBadge(onClear: () -> Unit, modifier: Modifier = Modifier) {
    val clearLabel = stringResource(R.string.sel_clear)
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(18.dp),
        modifier = modifier.border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp)),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.padding(start = 14.dp)) {
            Text(
                text = stringResource(R.string.sel_badge),
                color = EsquisseColors.StudioAccent,
                fontSize = 12.sp,
            )
            Box(
                contentAlignment = Alignment.Center,
                modifier = Modifier
                    .size(48.dp)
                    .clip(RoundedCornerShape(18.dp))
                    .clickable(role = Role.Button, onClick = onClear)
                    .semantics { contentDescription = clearLabel },
            ) {
                Icon(
                    imageVector = Icons.Default.Close,
                    contentDescription = null,
                    tint = EsquisseColors.StudioPaperDefault,
                    modifier = Modifier.size(18.dp),
                )
            }
        }
    }
}
