package fr.pilmil.esquisse.ui

import androidx.compose.animation.animateColorAsState
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.Close
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.input.ViewTransform
import fr.pilmil.esquisse.prefs.Handedness
import fr.pilmil.esquisse.prefs.InputProfile
import fr.pilmil.esquisse.prefs.OnboardingState
import kotlin.math.abs

/**
 * Étape 1 de l'onboarding (`specs/ux-onboarding.md` & `specs/design-system.md` A).
 */
@Composable
fun WelcomeOnboardingScreen(
    handedness: Handedness,
    inputProfile: InputProfile,
    onSelectHandedness: (Handedness) -> Unit,
    onSelectInputProfile: (InputProfile) -> Unit,
    onStart: () -> Unit,
    onSkip: () -> Unit,
) {
    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .fillMaxSize()
            .background(EsquisseColors.StationeryBg)
            .statusBarsPadding()
            .navigationBarsPadding()
            .padding(horizontal = 24.dp, vertical = 20.dp),
    ) {
        Column(
            verticalArrangement = Arrangement.spacedBy(22.dp),
            modifier = Modifier
                .widthIn(max = 620.dp)
                .verticalScroll(rememberScrollState()),
        ) {
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text(
                    text = stringResource(R.string.app_name),
                    color = EsquisseColors.StationeryInk,
                    fontFamily = FontFamily.Serif,
                    fontSize = 30.sp,
                    fontWeight = FontWeight.SemiBold,
                )
                Text(
                    text = stringResource(R.string.onboarding_subtitle),
                    color = EsquisseColors.StationeryMuted,
                    fontSize = 15.sp,
                )
            }

            // Choix 1 : main qui tient la tablette
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text(
                    text = stringResource(R.string.onboarding_hand_question),
                    color = EsquisseColors.StationeryInk,
                    fontSize = 16.sp,
                    fontWeight = FontWeight.Medium,
                )
                Row(
                    horizontalArrangement = Arrangement.spacedBy(12.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    ChoiceCard(
                        title = stringResource(R.string.onboarding_hand_right),
                        subtitle = stringResource(R.string.onboarding_hand_right_desc),
                        selected = handedness == Handedness.RIGHT_HANDED,
                        onClick = { onSelectHandedness(Handedness.RIGHT_HANDED) },
                        modifier = Modifier.weight(1f),
                    )
                    ChoiceCard(
                        title = stringResource(R.string.onboarding_hand_left),
                        subtitle = stringResource(R.string.onboarding_hand_left_desc),
                        selected = handedness == Handedness.LEFT_HANDED,
                        onClick = { onSelectHandedness(Handedness.LEFT_HANDED) },
                        modifier = Modifier.weight(1f),
                    )
                }
            }

            // Choix 2 : outil principal
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text(
                    text = stringResource(R.string.onboarding_tool_question),
                    color = EsquisseColors.StationeryInk,
                    fontSize = 16.sp,
                    fontWeight = FontWeight.Medium,
                )
                Row(
                    horizontalArrangement = Arrangement.spacedBy(12.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    ChoiceCard(
                        title = stringResource(R.string.onboarding_tool_finger),
                        subtitle = stringResource(R.string.onboarding_tool_finger_desc),
                        selected = inputProfile == InputProfile.FINGER_OR_SIMPLE_STYLUS,
                        onClick = { onSelectInputProfile(InputProfile.FINGER_OR_SIMPLE_STYLUS) },
                        modifier = Modifier.weight(1f),
                    )
                    ChoiceCard(
                        title = stringResource(R.string.onboarding_tool_stylus),
                        subtitle = stringResource(R.string.onboarding_tool_stylus_desc),
                        selected = inputProfile == InputProfile.PRESSURE_STYLUS,
                        onClick = { onSelectInputProfile(InputProfile.PRESSURE_STYLUS) },
                        modifier = Modifier.weight(1f),
                    )
                }
            }

            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
                modifier = Modifier.fillMaxWidth(),
            ) {
                TextButton(
                    onClick = onSkip,
                    modifier = Modifier.height(48.dp),
                ) {
                    Text(
                        text = stringResource(R.string.onboarding_skip),
                        color = EsquisseColors.StationeryMuted,
                        fontSize = 14.sp,
                    )
                }
                Button(
                    onClick = onStart,
                    shape = RoundedCornerShape(24.dp),
                    colors = ButtonDefaults.buttonColors(
                        containerColor = EsquisseColors.StationeryInk,
                        contentColor = EsquisseColors.StationeryBg,
                    ),
                    modifier = Modifier.height(50.dp),
                ) {
                    Text(
                        text = stringResource(R.string.onboarding_start),
                        fontSize = 15.sp,
                        fontWeight = FontWeight.Medium,
                        modifier = Modifier.padding(horizontal = 12.dp),
                    )
                }
            }
        }
    }
}

@Composable
private fun ChoiceCard(
    title: String,
    subtitle: String,
    selected: Boolean,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val bg = if (selected) EsquisseColors.StationeryCard else EsquisseColors.StationerySurface
    val border = if (selected) EsquisseColors.StationeryAccent else EsquisseColors.StationeryBorder
    Surface(
        color = bg,
        shape = RoundedCornerShape(18.dp),
        modifier = modifier
            .border(if (selected) 2.dp else 1.dp, border, RoundedCornerShape(18.dp))
            .clip(RoundedCornerShape(18.dp))
            .clickable(role = Role.RadioButton, onClick = onClick),
    ) {
        Column(
            verticalArrangement = Arrangement.spacedBy(4.dp),
            modifier = Modifier.padding(16.dp),
        ) {
            Text(
                text = title,
                color = EsquisseColors.StationeryInk,
                fontSize = 15.sp,
                fontWeight = FontWeight.SemiBold,
            )
            Text(
                text = subtitle,
                color = EsquisseColors.StationeryMuted,
                fontSize = 13.sp,
            )
        }
    }
}

/**
 * Étape 2 : les 3 pastilles non bloquantes du bac à sable sur la vraie toile.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun SandboxPillsOverlay(
    state: OnboardingState,
    onFinish: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(20.dp),
        modifier = modifier
            .widthIn(max = 720.dp)
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(20.dp)),
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp),
            modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp),
        ) {
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp),
                modifier = Modifier.weight(1f, fill = false),
            ) {
                GestureCheckPill(
                    label = stringResource(R.string.sandbox_step_stroke),
                    checked = state.hasDrawnStroke,
                )
                GestureCheckPill(
                    label = stringResource(R.string.sandbox_step_undo),
                    checked = state.hasUndoneTwoFingers,
                )
                GestureCheckPill(
                    label = stringResource(R.string.sandbox_step_transform),
                    checked = state.hasTransformedCanvas,
                )
            }
            Surface(
                color = if (state.allGesturesCompleted) {
                    EsquisseColors.StudioAccent
                } else {
                    EsquisseColors.StudioFloatingElevated
                },
                shape = RoundedCornerShape(18.dp),
                modifier = Modifier
                    .height(48.dp)
                    .clip(RoundedCornerShape(18.dp))
                    .clickable(role = Role.Button, onClick = onFinish),
            ) {
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier.padding(horizontal = 14.dp),
                ) {
                    Text(
                        text = stringResource(R.string.sandbox_done),
                        color = if (state.allGesturesCompleted) {
                            EsquisseColors.StationeryInk
                        } else {
                            EsquisseColors.StudioPaperDefault
                        },
                        fontSize = 13.sp,
                        fontWeight = FontWeight.SemiBold,
                    )
                }
            }
        }
    }
}

@Composable
private fun GestureCheckPill(
    label: String,
    checked: Boolean,
) {
    val bg by animateColorAsState(
        targetValue = if (checked) Color(0x33FFD580) else EsquisseColors.StudioFloatingElevated,
        label = "pillBg",
    )
    val borderColor by animateColorAsState(
        targetValue = if (checked) EsquisseColors.StudioAccent else EsquisseColors.StudioBorder,
        label = "pillBorder",
    )
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(6.dp),
        modifier = Modifier
            .clip(RoundedCornerShape(16.dp))
            .background(bg)
            .border(1.dp, borderColor, RoundedCornerShape(16.dp))
            .padding(horizontal = 10.dp, vertical = 6.dp),
    ) {
        Box(
            contentAlignment = Alignment.Center,
            modifier = Modifier
                .size(18.dp)
                .clip(CircleShape)
                .background(if (checked) EsquisseColors.StudioAccent else Color.Transparent)
                .border(
                    width = 1.dp,
                    color = if (checked) EsquisseColors.StudioAccent else EsquisseColors.StudioMutedLight,
                    shape = CircleShape,
                ),
        ) {
            if (checked) {
                Icon(
                    imageVector = Icons.Default.Check,
                    contentDescription = null,
                    tint = EsquisseColors.StationeryInk,
                    modifier = Modifier.size(12.dp),
                )
            }
        }
        Text(
            text = label,
            color = if (checked) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
            fontSize = 12.sp,
        )
    }
}

/**
 * Étape 3 : proposition anti-page blanche (« Feuille vierge teintée » vs « Briser la glace »).
 */
@Composable
fun IcebreakerChoiceOverlay(
    onChooseBlank: () -> Unit,
    onChooseIcebreaker: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Box(
        contentAlignment = Alignment.Center,
        modifier = modifier
            .fillMaxSize()
            .background(Color(0x66000000))
            .padding(24.dp),
    ) {
        Surface(
            color = EsquisseColors.StationeryBg,
            shape = RoundedCornerShape(24.dp),
            tonalElevation = 8.dp,
            modifier = Modifier
                .widthIn(max = 460.dp)
                .border(1.dp, EsquisseColors.StationeryBorder, RoundedCornerShape(24.dp)),
        ) {
            Column(
                verticalArrangement = Arrangement.spacedBy(14.dp),
                modifier = Modifier.padding(22.dp),
            ) {
                Text(
                    text = stringResource(R.string.icebreaker_title),
                    color = EsquisseColors.StationeryInk,
                    fontSize = 18.sp,
                    fontWeight = FontWeight.SemiBold,
                )
                Text(
                    text = stringResource(R.string.icebreaker_subtitle),
                    color = EsquisseColors.StationeryMuted,
                    fontSize = 14.sp,
                )
                Row(
                    horizontalArrangement = Arrangement.spacedBy(12.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    ChoiceCard(
                        title = stringResource(R.string.icebreaker_blank),
                        subtitle = stringResource(R.string.icebreaker_blank_desc),
                        selected = false,
                        onClick = onChooseBlank,
                        modifier = Modifier.weight(1f),
                    )
                    ChoiceCard(
                        title = stringResource(R.string.icebreaker_warm),
                        subtitle = stringResource(R.string.icebreaker_warm_desc),
                        selected = true,
                        onClick = onChooseIcebreaker,
                        modifier = Modifier.weight(1f),
                    )
                }
            }
        }
    }
}

/**
 * Amorce légère dessinée en surimpression Compose, hors document, alignée avec la feuille
 * via [viewTransform] et effaçable d'un geste (tap ou balayage sur la pastille).
 */
@Composable
fun IcebreakerComposeOverlay(
    canvasWidth: Int,
    canvasHeight: Int,
    viewTransform: ViewTransform,
    onDismiss: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Box(modifier = modifier.fillMaxSize()) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val w = canvasWidth.toFloat().coerceAtLeast(256f)
            val h = canvasHeight.toFloat().coerceAtLeast(256f)

            fun pt(nx: Float, ny: Float): Offset {
                val p = viewTransform.canvasToScreen(nx * w, ny * h)
                return Offset(p.x, p.y)
            }

            val guideColor = Color(0x558B8477)
            val dashEffect = PathEffect.dashPathEffect(floatArrayOf(14f, 10f), 0f)
            val stroke = Stroke(width = 2.dp.toPx(), pathEffect = dashEffect)

            // 3 cercles d'échauffement équilibrés
            val r1 = 0.13f * kotlin.math.min(w, h) * viewTransform.zoom
            val r2 = 0.085f * kotlin.math.min(w, h) * viewTransform.zoom
            val r3 = 0.06f * kotlin.math.min(w, h) * viewTransform.zoom
            drawCircle(color = guideColor, radius = r1, center = pt(0.45f, 0.44f), style = stroke)
            drawCircle(color = guideColor, radius = r2, center = pt(0.62f, 0.36f), style = stroke)
            drawCircle(color = guideColor, radius = r3, center = pt(0.32f, 0.60f), style = stroke)

            // Courbe souple de composition hors document
            val curve = Path().apply {
                val p0 = pt(0.22f, 0.70f)
                val p1 = pt(0.38f, 0.30f)
                val p2 = pt(0.60f, 0.68f)
                val p3 = pt(0.78f, 0.32f)
                moveTo(p0.x, p0.y)
                cubicTo(p1.x, p1.y, p2.x, p2.y, p3.x, p3.y)
            }
            drawPath(path = curve, color = guideColor, style = stroke)
        }

        Surface(
            color = EsquisseColors.StudioFloatingBg,
            shape = RoundedCornerShape(18.dp),
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .navigationBarsPadding()
                .padding(bottom = 16.dp)
                .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp))
                .pointerInput(Unit) {
                    var totalDx = 0f
                    detectHorizontalDragGestures(
                        onDragStart = { totalDx = 0f },
                        onHorizontalDrag = { _, dragAmount ->
                            totalDx += dragAmount
                            if (abs(totalDx) > 48f) {
                                onDismiss()
                            }
                        },
                    )
                }
                .clip(RoundedCornerShape(18.dp))
                .clickable(role = Role.Button, onClick = onDismiss),
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.padding(horizontal = 14.dp, vertical = 10.dp),
            ) {
                Text(
                    text = stringResource(R.string.icebreaker_clear_hint),
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 12.sp,
                )
                Icon(
                    imageVector = Icons.Default.Close,
                    contentDescription = stringResource(R.string.icebreaker_clear_action),
                    tint = EsquisseColors.StudioAccent,
                    modifier = Modifier.size(16.dp),
                )
            }
        }
    }
}

/**
 * Infobulle non bloquante de découverte rapide (4 astuces parcourables ou fermables à tout moment).
 */
@Composable
fun OnboardingTooltipsCard(
    tipIndex: Int,
    onNext: () -> Unit,
    onDismiss: () -> Unit,
    onOpenGuide: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val tips = listOf(
        R.string.onboarding_tip_1_title to R.string.onboarding_tip_1_body,
        R.string.onboarding_tip_2_title to R.string.onboarding_tip_2_body,
        R.string.onboarding_tip_3_title to R.string.onboarding_tip_3_body,
        R.string.onboarding_tip_4_title to R.string.onboarding_tip_4_body,
    )
    val safeIndex = tipIndex.coerceIn(0, tips.lastIndex)
    val (titleId, bodyId) = tips[safeIndex]
    val isLast = safeIndex == tips.lastIndex

    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(16.dp),
        modifier = modifier
            .widthIn(max = 520.dp)
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(16.dp)),
    ) {
        Column(
            verticalArrangement = Arrangement.spacedBy(6.dp),
            modifier = Modifier.padding(horizontal = 14.dp, vertical = 10.dp),
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text(
                    text = stringResource(R.string.onboarding_tip_step, safeIndex + 1, tips.size) +
                        " · " + stringResource(titleId),
                    color = EsquisseColors.StudioAccent,
                    fontSize = 12.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.weight(1f),
                )
                Icon(
                    imageVector = Icons.Default.Close,
                    contentDescription = stringResource(R.string.onboarding_tip_close),
                    tint = EsquisseColors.StudioMutedLight,
                    modifier = Modifier
                        .size(20.dp)
                        .clip(CircleShape)
                        .clickable(role = Role.Button, onClick = onDismiss),
                )
            }
            Text(
                text = stringResource(bodyId),
                color = EsquisseColors.StudioPaperDefault,
                fontSize = 12.sp,
                lineHeight = 16.sp,
            )
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
                modifier = Modifier.fillMaxWidth(),
            ) {
                TextButton(onClick = onOpenGuide) {
                    Text(
                        text = stringResource(R.string.onboarding_tip_open_guide),
                        color = EsquisseColors.StudioMutedLight,
                        fontSize = 12.sp,
                    )
                }
                TextButton(onClick = if (isLast) onDismiss else onNext) {
                    Text(
                        text = stringResource(if (isLast) R.string.onboarding_tip_close else R.string.onboarding_tip_next),
                        color = EsquisseColors.StudioAccent,
                        fontSize = 12.sp,
                        fontWeight = FontWeight.SemiBold,
                    )
                }
            }
        }
    }
}
