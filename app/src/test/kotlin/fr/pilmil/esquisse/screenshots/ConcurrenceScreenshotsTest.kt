package fr.pilmil.esquisse.screenshots

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import app.cash.paparazzi.DeviceConfig
import app.cash.paparazzi.Paparazzi
import fr.pilmil.esquisse.atelier.ExportFormat
import fr.pilmil.esquisse.engine.DeviceClass
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.export.ExchangeExportAuditReport
import fr.pilmil.esquisse.export.ExchangeExportIssue
import fr.pilmil.esquisse.export.ExchangeIssueCode
import fr.pilmil.esquisse.export.ExchangeIssueKind
import fr.pilmil.esquisse.input.GestureArbiter
import fr.pilmil.esquisse.prefs.GestureProfiles
import fr.pilmil.esquisse.prefs.Handedness
import fr.pilmil.esquisse.input.PressureCurve
import fr.pilmil.esquisse.ui.BrushPopover
import fr.pilmil.esquisse.ui.ColorPopover
import fr.pilmil.esquisse.ui.EsquisseStationeryTheme
import fr.pilmil.esquisse.ui.EsquisseStudioTheme
import fr.pilmil.esquisse.ui.ExchangeExportWarningDialog
import fr.pilmil.esquisse.ui.SettingsPopover
import org.junit.Rule
import org.junit.Test
import java.util.Locale

class ConcurrenceScreenshotsTest {
    @get:Rule
    val paparazzi = Paparazzi(
        deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "fr", fontScale = 1f),
        theme = "android:Theme.Material.Light.NoActionBar",
        maxPercentDifference = 0.2,
        useDeviceResolution = true,
    )

    init {
        Locale.setDefault(Locale.FRENCH)
    }

    @Test
    fun settingsStudioDark() {
        paparazzi.snapshot {
            EsquisseStudioTheme { PanelFrame { SampleSettings() } }
        }
    }

    @Test
    fun settingsStationeryLight() {
        paparazzi.snapshot {
            EsquisseStationeryTheme { PanelFrame { SampleSettings() } }
        }
    }

    @Test
    fun colorStudioDark() {
        paparazzi.snapshot {
            EsquisseStudioTheme { PanelFrame { SampleColor() } }
        }
    }

    @Test
    fun colorStationeryLight() {
        paparazzi.snapshot {
            EsquisseStationeryTheme { PanelFrame { SampleColor() } }
        }
    }

    @Test
    fun brushesAtelierStudioDark() {
        paparazzi.snapshot {
            EsquisseStudioTheme { PanelFrame { SampleAtelierBrushes() } }
        }
    }

    @Test
    fun exportAuditWarningStudioDark() {
        val report = ExchangeExportAuditReport(
            format = ExportFormat.ORA,
            issues = listOf(
                ExchangeExportIssue(ExchangeIssueCode.VECTOR_RASTERIZED, ExchangeIssueKind.FLATTENED, 2, listOf("Encrage", "Bulles")),
                ExchangeExportIssue(ExchangeIssueCode.ADJUSTMENT_LOST, ExchangeIssueKind.LOST, 1, listOf("Contraste")),
                ExchangeExportIssue(ExchangeIssueCode.ORA_BLEND_ADD_VARIABLE, ExchangeIssueKind.ADAPTED, 1, listOf("Reflets")),
            ),
        )
        paparazzi.snapshot {
            EsquisseStudioTheme {
                PanelFrame {
                    ExchangeExportWarningDialog(report = report, onDismiss = {}, onProceed = {})
                }
            }
        }
    }

    @Test
    fun exportAuditWarningDe2xLight() {
        val report = ExchangeExportAuditReport(
            format = ExportFormat.PSD,
            issues = listOf(
                ExchangeExportIssue(ExchangeIssueCode.ADJUSTMENT_LOST, ExchangeIssueKind.LOST, 1, listOf("Farbbalance")),
                ExchangeExportIssue(ExchangeIssueCode.PSD_BLEND_ADD_MAPPED, ExchangeIssueKind.ADAPTED, 1, listOf("Licht")),
            ),
        )
        paparazzi.unsafeUpdateConfig(
            deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "de", fontScale = 2f),
        )
        Locale.setDefault(Locale.GERMAN)
        try {
            paparazzi.snapshot {
                EsquisseStationeryTheme {
                    PanelFrame {
                        ExchangeExportWarningDialog(report = report, onDismiss = {}, onProceed = {})
                    }
                }
            }
        } finally {
            Locale.setDefault(Locale.FRENCH)
        }
    }

    @Composable
    private fun PanelFrame(content: @Composable () -> Unit) {
        Box(
            contentAlignment = Alignment.Center,
            modifier = Modifier
                .fillMaxSize()
                .background(MaterialTheme.colorScheme.background)
                .safeDrawingPadding()
                .padding(16.dp),
        ) {
            content()
        }
    }

    @Composable
    private fun SampleSettings() {
        SettingsPopover(
            stylusOnlyMode = false,
            palmThresholdMm = GestureArbiter.DEFAULT_PALM_THRESHOLD_MM,
            handedness = Handedness.RIGHT_HANDED,
            stringPullDp = 6f,
            quickShape = true,
            gestureProfiles = GestureProfiles.migrated(0f, PressureCurve.LINEAR, "Standard"),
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

    @Composable
    private fun SampleColor() {
        ColorPopover(
            currentColorArgb = 0xFFC78A28.toInt(),
            previousColorArgb = 0xFF2E4B57.toInt(),
            recentColors = listOf(
                0xFFC78A28.toInt(),
                0xFF2E4B57.toInt(),
                0xFF9E5A3C.toInt(),
                0xFF4A5E46.toInt(),
                0xFF141413.toInt(),
            ),
            onColorPreview = {},
            onColorCommitted = {},
        )
    }

    @Composable
    private fun SampleAtelierBrushes() {
        BrushPopover(
            selectedBrushId = EsquisseConstants.BRUSH_PENCIL,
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
            isAtelierMode = true,
            deviceClass = DeviceClass.POWERFUL,
            selectedExtendedBrushId = "atelier_graphite_6b",
        )
    }
}
