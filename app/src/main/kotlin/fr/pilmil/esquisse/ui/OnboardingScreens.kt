package fr.pilmil.esquisse.ui

import androidx.compose.animation.animateColorAsState
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.Close
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.input.ViewTransform
import fr.pilmil.esquisse.prefs.InputProfile
import fr.pilmil.esquisse.prefs.OnboardingState
import kotlin.math.abs

/**
 * Étape 1 de l'onboarding (`specs/ux-onboarding.md` & `specs/design-system.md` A).
 */
@Composable
fun WelcomeOnboardingScreen(
    inputProfile: InputProfile,
    onSelectInputProfile: (InputProfile) -> Unit,
    onStart: () -> Unit,
    onSkip: () -> Unit,
) {
    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .fillMaxSize()
            .background(EsquisseColors.StationeryBg)
            .safeDrawingPadding()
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

            // La main n'est plus demandée : la barre des curseurs s'aimante au bord que l'on choisit en la glissant.
            // Choix : outil principal
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text(
                    text = stringResource(R.string.onboarding_tool_question),
                    color = EsquisseColors.StationeryInk,
                    fontSize = 16.sp,
                    fontWeight = FontWeight.Medium,
                )
                OnboardingChoices(
                    choicesModifier = Modifier.selectableGroup(),
                    first = { modifier ->
                        ChoiceCard(
                            title = stringResource(R.string.onboarding_tool_finger),
                            subtitle = stringResource(R.string.onboarding_tool_finger_desc),
                            selected = inputProfile == InputProfile.FINGER_OR_SIMPLE_STYLUS,
                            onClick = { onSelectInputProfile(InputProfile.FINGER_OR_SIMPLE_STYLUS) },
                            modifier = modifier,
                        )
                    },
                    second = { modifier ->
                        ChoiceCard(
                            title = stringResource(R.string.onboarding_tool_stylus),
                            subtitle = stringResource(R.string.onboarding_tool_stylus_desc),
                            selected = inputProfile == InputProfile.PRESSURE_STYLUS,
                            onClick = { onSelectInputProfile(InputProfile.PRESSURE_STYLUS) },
                            modifier = modifier,
                        )
                    },
                )
            }

            Column(
                horizontalAlignment = Alignment.CenterHorizontally,
                modifier = Modifier.fillMaxWidth(),
            ) {
                Button(
                    onClick = onStart,
                    shape = RoundedCornerShape(24.dp),
                    colors = ButtonDefaults.buttonColors(
                        containerColor = EsquisseColors.StationeryInk,
                        contentColor = EsquisseColors.StationeryBg,
                    ),
                    modifier = Modifier.fillMaxWidth().heightIn(min = 50.dp),
                ) {
                    Text(stringResource(R.string.onboarding_start), fontWeight = FontWeight.Medium)
                }
                TextButton(onClick = onSkip, modifier = Modifier.heightIn(min = 48.dp)) {
                    Text(stringResource(R.string.onboarding_skip), color = EsquisseColors.StationeryMuted)
                }
            }
        }
    }
}

@Composable
private fun OnboardingChoices(
    first: @Composable (Modifier) -> Unit,
    second: @Composable (Modifier) -> Unit,
    choicesModifier: Modifier = Modifier,
) {
    BoxWithConstraints(Modifier.fillMaxWidth().then(choicesModifier)) {
        if (maxWidth < 400.dp) {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                first(Modifier.fillMaxWidth())
                second(Modifier.fillMaxWidth())
            }
        } else {
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                first(Modifier.weight(1f))
                second(Modifier.weight(1f))
            }
        }
    }
}

@Composable
private fun ChoiceCard(
    title: String,
    subtitle: String,
    selected: Boolean? = null,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val bg = if (selected == true) EsquisseColors.StationeryCard else EsquisseColors.StationerySurface
    val border = if (selected == true) EsquisseColors.StationeryAccentInk else EsquisseColors.StationeryBorder
    val action = if (selected == null) {
        Modifier.clickable(role = Role.Button, onClick = onClick)
    } else {
        Modifier.selectable(selected = selected, role = Role.RadioButton, onClick = onClick)
    }
    Surface(
        color = bg,
        shape = RoundedCornerShape(18.dp),
        modifier = modifier
            .border(if (selected == true) 2.dp else 1.dp, border, RoundedCornerShape(18.dp))
            .clip(RoundedCornerShape(18.dp))
            .then(action),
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
    onToggleHelp: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val steps = listOf(
        R.string.sandbox_step_stroke to state.hasDrawnStroke,
        R.string.sandbox_step_undo to state.hasUndoneTwoFingers,
        R.string.sandbox_step_transform to state.hasTransformedCanvas,
    )
    val compactByDefault = LocalConfiguration.current.screenWidthDp < 600
    var collapsed by rememberSaveable { mutableStateOf(compactByDefault) }
    val doneCount = steps.count { it.second }
    if (collapsed) {
        Surface(
            color = EsquisseColors.StudioFloatingBg,
            shape = RoundedCornerShape(18.dp),
            modifier = modifier
                .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp))
                .clickable(role = Role.Button) { collapsed = false },
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                modifier = Modifier.padding(start = 12.dp, end = 8.dp, top = 6.dp, bottom = 6.dp),
            ) {
                Text(
                    text = stringResource(R.string.sandbox_collapsed_fmt, doneCount, steps.size),
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 12.sp,
                )
                Icon(
                    imageVector = Icons.Default.ExpandMore,
                    contentDescription = stringResource(R.string.action_expand),
                    tint = EsquisseColors.StudioAccent,
                    modifier = Modifier.size(16.dp),
                )
            }
        }
        return
    }
    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(18.dp),
        modifier = modifier
            .widthIn(max = 720.dp)
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp)),
    ) {
        BoxWithConstraints(Modifier.padding(horizontal = 10.dp, vertical = 4.dp)) {
            val shortGuide = maxWidth < 420.dp
            val visibleSteps = if (shortGuide) {
                listOf(steps.firstOrNull { !it.second } ?: steps.last())
            } else {
                steps
            }
            Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    FlowRow(
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        verticalArrangement = Arrangement.spacedBy(6.dp),
                        modifier = Modifier.weight(1f, fill = false),
                    ) {
                        visibleSteps.forEach { (label, checked) ->
                            GestureCheckPill(label = stringResource(label), checked = checked)
                        }
                    }
                    IconButton(onClick = { collapsed = true }, modifier = Modifier.size(48.dp)) {
                        Icon(
                            imageVector = Icons.Default.ExpandLess,
                            contentDescription = stringResource(R.string.action_collapse),
                            tint = EsquisseColors.StudioMutedLight,
                            modifier = Modifier.size(18.dp),
                        )
                    }
                }
                FlowRow(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                    TextButton(onClick = onFinish, modifier = Modifier.heightIn(min = 48.dp)) {
                        Text(stringResource(R.string.sandbox_done), color = EsquisseColors.StudioAccent, fontSize = 13.sp)
                    }
                    TextButton(onClick = onToggleHelp, modifier = Modifier.heightIn(min = 48.dp)) {
                        Text(stringResource(R.string.sandbox_help), color = EsquisseColors.StudioPaperDefault, fontSize = 13.sp)
                    }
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
    val doneLabel = stringResource(R.string.guides_done)
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(6.dp),
        modifier = Modifier
            .semantics(mergeDescendants = true) {
                if (checked) stateDescription = doneLabel
            }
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
            .safeDrawingPadding()
            .padding(16.dp),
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
                modifier = Modifier.verticalScroll(rememberScrollState()).padding(20.dp),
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
                OnboardingChoices(
                    first = { modifier ->
                        ChoiceCard(
                            title = stringResource(R.string.icebreaker_blank),
                            subtitle = stringResource(R.string.icebreaker_blank_desc),
                            onClick = onChooseBlank,
                            modifier = modifier,
                        )
                    },
                    second = { modifier ->
                        ChoiceCard(
                            title = stringResource(R.string.icebreaker_warm),
                            subtitle = stringResource(R.string.icebreaker_warm_desc),
                            onClick = onChooseIcebreaker,
                            modifier = modifier,
                        )
                    },
                )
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
                IconButton(onClick = onDismiss, modifier = Modifier.size(48.dp)) {
                    Icon(
                        imageVector = Icons.Default.Close,
                        contentDescription = stringResource(R.string.onboarding_tip_close),
                        tint = EsquisseColors.StudioMutedLight,
                        modifier = Modifier.size(20.dp),
                    )
                }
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
                TextButton(onClick = onOpenGuide, modifier = Modifier.heightIn(min = 48.dp)) {
                    Text(
                        text = stringResource(R.string.onboarding_tip_open_guide),
                        color = EsquisseColors.StudioMutedLight,
                        fontSize = 12.sp,
                    )
                }
                TextButton(
                    onClick = if (isLast) onDismiss else onNext,
                    modifier = Modifier.heightIn(min = 48.dp),
                ) {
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
