package fr.pilmil.esquisse.screenshots

import android.content.Intent
import androidx.activity.compose.LocalActivityResultRegistryOwner
import androidx.activity.result.ActivityResultRegistry
import androidx.activity.result.ActivityResultRegistryOwner
import androidx.activity.result.contract.ActivityResultContract
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.core.app.ActivityOptionsCompat
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.color.UserPalette
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.input.GestureArbiter
import fr.pilmil.esquisse.input.PressureCurve
import fr.pilmil.esquisse.library.CarnetEntry
import fr.pilmil.esquisse.library.CarnetMeta
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.FeuilletMeta
import fr.pilmil.esquisse.library.GridType
import fr.pilmil.esquisse.library.PaperTint
import fr.pilmil.esquisse.prefs.GestureProfiles
import fr.pilmil.esquisse.prefs.Handedness
import fr.pilmil.esquisse.prefs.InputProfile
import fr.pilmil.esquisse.ui.BrushPopover
import fr.pilmil.esquisse.ui.ColorPopover
import fr.pilmil.esquisse.ui.EsquisseColors
import fr.pilmil.esquisse.ui.EsquisseStationeryTheme
import fr.pilmil.esquisse.ui.EsquisseStudioTheme
import fr.pilmil.esquisse.ui.GalleryScreen
import fr.pilmil.esquisse.ui.SettingsPopover
import fr.pilmil.esquisse.ui.WelcomeOnboardingScreen
import java.io.File

internal object PhoneScreenshotFixtures {

    fun sampleCarnets(french: Boolean): List<CarnetEntry> {
        val now = 1_765_000_000_000L
        val carnet1Id = "demo-carnet-1"
        val carnet2Id = "demo-carnet-2"
        val dummyDir = File("/tmp/esquisse-demo")
        val sheets1 = listOf(
            FeuilletEntry(
                carnetId = carnet1Id,
                meta = FeuilletMeta(
                    id = "demo-sheet-1",
                    title = if (french) "Collines du soir" else "Evening Hills",
                    paperColorArgb = PaperTint.GOLDEN_CREAM.argb,
                    gridType = GridType.DOTS,
                    widthPx = 2048,
                    heightPx = 2048,
                    createdAtMs = now - 86_400_000L,
                    updatedAtMs = now - 3_600_000L,
                ),
                dir = dummyDir,
                thumbFile = File(dummyDir, "missing1.png"),
            ),
            FeuilletEntry(
                carnetId = carnet1Id,
                meta = FeuilletMeta(
                    id = "demo-sheet-2",
                    title = if (french) "Étude botanique" else "Botanical Study",
                    paperColorArgb = PaperTint.DEFAULT.argb,
                    gridType = GridType.NONE,
                    widthPx = 1920,
                    heightPx = 2560,
                    createdAtMs = now - 172_800_000L,
                    updatedAtMs = now - 7_200_000L,
                ),
                dir = dummyDir,
                thumbFile = File(dummyDir, "missing2.png"),
            ),
            FeuilletEntry(
                carnetId = carnet1Id,
                meta = FeuilletMeta(
                    id = "demo-sheet-3",
                    title = if (french) "Croquis rapide" else "Quick Sketch",
                    paperColorArgb = PaperTint.MIST_BLUE.argb,
                    gridType = GridType.SQUARES,
                    widthPx = 1920,
                    heightPx = 2560,
                    createdAtMs = now - 259_200_000L,
                    updatedAtMs = now - 10_800_000L,
                ),
                dir = dummyDir,
                thumbFile = File(dummyDir, "missing3.png"),
            ),
        )
        val c1 = CarnetEntry(
            meta = CarnetMeta(
                id = carnet1Id,
                title = if (french) "Carnet d'automne" else "Autumn Sketchbook",
                coverColorArgb = CarnetMeta.COVER_PALETTE[0],
                createdAtMs = now - 604_800_000L,
                updatedAtMs = now - 3_600_000L,
            ),
            dir = dummyDir,
            feuillets = sheets1,
        )
        val c2 = CarnetEntry(
            meta = CarnetMeta(
                id = carnet2Id,
                title = if (french) "Recherches" else "Studies",
                coverColorArgb = CarnetMeta.COVER_PALETTE[2],
                createdAtMs = now - 1_209_600_000L,
                updatedAtMs = now - 86_400_000L,
            ),
            dir = dummyDir,
            feuillets = emptyList(),
        )
        return listOf(c1, c2)
    }

    private val dummyRegistryOwner = object : ActivityResultRegistryOwner {
        override val activityResultRegistry = object : ActivityResultRegistry() {
            override fun <I, O> onLaunch(
                requestCode: Int,
                contract: ActivityResultContract<I, O>,
                input: I,
                options: ActivityOptionsCompat?,
            ) = Unit
        }
    }

    @Composable
    fun GallerySnapshot(french: Boolean) {
        val carnets = sampleCarnets(french)
        CompositionLocalProvider(LocalActivityResultRegistryOwner provides dummyRegistryOwner) {
            EsquisseStationeryTheme {
                GalleryScreen(
                    carnets = carnets,
                    selectedCarnetId = carnets.first().meta.id,
                    thumbVersion = 0,
                    onSelectCarnet = {},
                    onOpenFeuillet = {},
                    onCreateQuickFeuillet = { _, _, _ -> },
                    onCreateCustomFeuillet = { _, _, _, _, _, _, _, _ -> },
                    onRenameFeuillet = { _, _, _ -> },
                    onUpdateFeuilletStyle = { _, _, _, _ -> },
                    onDuplicateFeuillet = { _, _ -> },
                    onDeleteFeuillet = { _, _ -> },
                    onCreateCarnet = { _, _ -> },
                    onRenameCarnet = { _, _ -> },
                    onDuplicateCarnet = {},
                    onDeleteCarnet = {},
                    onMeasureCarnetBytes = { 0L },
                    onBackupCarnet = { _, _, _ -> Result.success(Unit) },
                    onRestoreCarnet = { _, _ -> Result.success(carnets.first()) },
                    onImportJournal = { _, _ -> Result.success(carnets.first().feuillets.first()) },
                    onOpenWithPrompt = { _, _, _, _ -> },
                )
            }
        }
    }

    @Composable
    fun OnboardingSnapshot() {
        EsquisseStationeryTheme {
            WelcomeOnboardingScreen(
                inputProfile = InputProfile.FINGER_OR_SIMPLE_STYLUS,
                onSelectInputProfile = {},
                onStart = {},
                onSkip = {},
            )
        }
    }

    @Composable
    fun SketchBackdrop() {
        Box(
            modifier = Modifier
                .fillMaxSize()
                .background(EsquisseColors.StudioWorkspaceBg)
                .padding(18.dp),
        ) {
            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .background(EsquisseColors.StudioPaperDefault),
            ) {
                Canvas(modifier = Modifier.fillMaxSize()) {
                    val w = size.width
                    val h = size.height
                    // Collines stylisées au crayon/lavis
                    val hill1 = Path().apply {
                        moveTo(0f, h * 0.68f)
                        cubicTo(w * 0.25f, h * 0.56f, w * 0.58f, h * 0.72f, w, h * 0.60f)
                        lineTo(w, h)
                        lineTo(0f, h)
                        close()
                    }
                    drawPath(hill1, color = Color(0x33768B6E))

                    val hill2 = Path().apply {
                        moveTo(0f, h * 0.76f)
                        cubicTo(w * 0.32f, h * 0.82f, w * 0.65f, h * 0.65f, w, h * 0.75f)
                        lineTo(w, h)
                        lineTo(0f, h)
                        close()
                    }
                    drawPath(hill2, color = Color(0x444A5E46))

                    // Traits de crayon esquissés
                    val contour = Path().apply {
                        moveTo(w * 0.08f, h * 0.66f)
                        cubicTo(w * 0.28f, h * 0.54f, w * 0.58f, h * 0.70f, w * 0.94f, h * 0.59f)
                    }
                    drawPath(
                        contour,
                        color = Color(0xCC2C2A28),
                        style = Stroke(width = 4.5f, cap = StrokeCap.Round, join = StrokeJoin.Round),
                    )

                    // Soleil discret à l'aquarelle
                    drawCircle(
                        color = Color(0x55D99B38),
                        radius = w * 0.11f,
                        center = Offset(w * 0.74f, h * 0.24f),
                    )
                    drawCircle(
                        color = Color(0x99C78A28),
                        radius = w * 0.08f,
                        center = Offset(w * 0.74f, h * 0.24f),
                        style = Stroke(width = 3f),
                    )
                }
            }
        }
    }

    @Composable
    fun BrushesSnapshot() {
        EsquisseStudioTheme {
            Box(modifier = Modifier.fillMaxSize()) {
                SketchBackdrop()
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .fillMaxSize()
                        .safeDrawingPadding()
                        .padding(16.dp),
                ) {
                    BrushPopover(
                        selectedBrushId = EsquisseConstants.BRUSH_WATERCOLOR,
                        selectedCustomBrushId = null,
                        isEraserActive = false,
                        previewColorArgb = 0xFFC78A28.toInt(),
                        onOpenColors = {},
                        customBrushes = emptyList(),
                        brushAdjustments = emptyMap(),
                        onSelectBrush = {},
                        onSelectCustomBrush = {},
                        onEditPreset = {},
                        onCreateCustomBrush = {},
                        onEditCustomBrush = {},
                        onDuplicateCustomBrush = {},
                        onExportCustomBrush = {},
                        onDeleteCustomBrush = {},
                        onImportCustomBrush = {},
                        onExportBrushPack = {},
                    )
                }
            }
        }
    }

    @Composable
    fun ColorsSnapshot(french: Boolean, paletteName: String? = null) {
        val palettes = listOf(
            UserPalette(
                id = "demo-pal",
                name = paletteName ?: if (french) "Terres & ocres" else "Earth & Ochre",
                colors = listOf(
                    0xFFC78A28.toInt(),
                    0xFF9E5A3C.toInt(),
                    0xFF4A5E46.toInt(),
                    0xFF34495E.toInt(),
                    0xFFE5D4B3.toInt(),
                ),
            ),
        )
        EsquisseStudioTheme {
            Box(modifier = Modifier.fillMaxSize()) {
                SketchBackdrop()
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .fillMaxSize()
                        .safeDrawingPadding()
                        .padding(16.dp),
                ) {
                    ColorPopover(
                        currentColorArgb = 0xFFC78A28.toInt(),
                        previousColorArgb = 0xFF4A5E46.toInt(),
                        recentColors = listOf(
                            0xFFC78A28.toInt(),
                            0xFF4A5E46.toInt(),
                            0xFF9E5A3C.toInt(),
                            0xFF34495E.toInt(),
                        ),
                        onColorPreview = {},
                        onColorCommitted = {},
                        userPalettes = palettes,
                    )
                }
            }
        }
    }

    @Composable
    fun SettingsSnapshot() {
        EsquisseStudioTheme {
            Box(modifier = Modifier.fillMaxSize()) {
                SketchBackdrop()
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .fillMaxSize()
                        .safeDrawingPadding()
                        .padding(16.dp),
                ) {
                    SettingsPopover(
                        stylusOnlyMode = false,
                        palmThresholdMm = GestureArbiter.DEFAULT_PALM_THRESHOLD_MM,
                        handedness = Handedness.RIGHT_HANDED,
                        stringPullDp = 0f,
                        quickShape = true,
                        gestureProfiles = GestureProfiles.migrated(
                            0f,
                            PressureCurve.LINEAR,
                            stringResource(R.string.ux_f_profile_default_name),
                        ),
                        pressureAvailable = true,
                        onToggleStylusOnly = {},
                        onPalmThresholdChange = {},
                        onChangeHandedness = {},
                        onStringPullChange = {},
                        onQuickShapeChange = {},
                        onGestureProfilesChange = {},
                        onReplayGestures = {},
                    )
                }
            }
        }
    }
}
