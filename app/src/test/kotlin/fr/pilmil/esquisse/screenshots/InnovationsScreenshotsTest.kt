package fr.pilmil.esquisse.screenshots

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.ui.Modifier
import app.cash.paparazzi.DeviceConfig
import app.cash.paparazzi.Paparazzi
import fr.pilmil.esquisse.ui.AtelierInnovationsState
import fr.pilmil.esquisse.ui.BlindRadialOverlay
import fr.pilmil.esquisse.ui.EsquisseStationeryTheme
import fr.pilmil.esquisse.ui.EsquisseStudioTheme
import fr.pilmil.esquisse.ui.InnovationsPanelDialog
import fr.pilmil.esquisse.ui.ProportionGridMode
import fr.pilmil.esquisse.ui.TimedStudyBanner
import org.junit.Rule
import org.junit.Test
import java.util.Locale

class InnovationsScreenshotsTest {

    @get:Rule
    val paparazzi = Paparazzi(
        deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "fr", fontScale = 1f),
        theme = "android:Theme.Material.Light.NoActionBar",
        maxPercentDifference = 0.1,
        useDeviceResolution = true,
    )

    private val sampleSwatches = listOf(0xFF1F4E79.toInt(), 0xFFD9A441.toInt(), 0xFFB24C3D.toInt(), 0xFF2B2D2F.toInt())

    @Test
    fun innovationsPanel_stationery_fr() {
        Locale.setDefault(Locale.FRENCH)
        paparazzi.snapshot {
            EsquisseStationeryTheme {
                InnovationsPanelDialog(
                    state = AtelierInnovationsState(
                        spectralMix = true,
                        proportionGrid = ProportionGridMode.THIRDS,
                    ),
                    swatches = sampleSwatches,
                    onStateChange = {},
                    onPickSwatch = {},
                    onQuickFlip = {},
                    onOpenRadialMenu = {},
                    onPickStudyImages = {},
                    onStartStudy = {},
                    onExportTandemPatch = {},
                    onImportTandemPatch = {},
                    onExportWorkshopTimelapse = {},
                    onDismiss = {},
                )
            }
        }
    }

    @Test
    fun innovationsPanel_studio_en() {
        Locale.setDefault(Locale.ENGLISH)
        paparazzi.unsafeUpdateConfig(deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "en", fontScale = 1f))
        paparazzi.snapshot {
            EsquisseStudioTheme {
                InnovationsPanelDialog(
                    state = AtelierInnovationsState(
                        impastoRelief = true,
                        comicGridEnabled = true,
                    ),
                    swatches = sampleSwatches,
                    onStateChange = {},
                    onPickSwatch = {},
                    onQuickFlip = {},
                    onOpenRadialMenu = {},
                    onPickStudyImages = {},
                    onStartStudy = {},
                    onExportTandemPatch = {},
                    onImportTandemPatch = {},
                    onExportWorkshopTimelapse = {},
                    onDismiss = {},
                )
            }
        }
    }

    @Test
    fun innovationsPanel_de_2x() {
        Locale.setDefault(Locale.GERMAN)
        paparazzi.unsafeUpdateConfig(deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "de", fontScale = 2f))
        paparazzi.snapshot {
            EsquisseStudioTheme {
                InnovationsPanelDialog(
                    state = AtelierInnovationsState(studioMirrorBw = true),
                    swatches = sampleSwatches,
                    onStateChange = {},
                    onPickSwatch = {},
                    onQuickFlip = {},
                    onOpenRadialMenu = {},
                    onPickStudyImages = {},
                    onStartStudy = {},
                    onExportTandemPatch = {},
                    onImportTandemPatch = {},
                    onExportWorkshopTimelapse = {},
                    onDismiss = {},
                )
            }
        }
    }

    @Test
    fun blindRadial_studio_fr() {
        Locale.setDefault(Locale.FRENCH)
        paparazzi.unsafeUpdateConfig(deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "fr", fontScale = 1f))
        paparazzi.snapshot {
            EsquisseStudioTheme {
                Box(modifier = Modifier.fillMaxSize()) {
                    BlindRadialOverlay(
                        sectorLabels = listOf("Brosse", "Gomme", "Pipette", "Annuler", "Rétablir", "Miroir", "N&B", "Calques"),
                        onSelectSector = {},
                        onDismiss = {},
                    )
                }
            }
        }
    }

    @Test
    fun timedStudy_de_2x() {
        Locale.setDefault(Locale.GERMAN)
        paparazzi.unsafeUpdateConfig(deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "de", fontScale = 2f))
        paparazzi.snapshot {
            EsquisseStationeryTheme {
                TimedStudyBanner(
                    poseIndex = 1,
                    totalPoses = 5,
                    remainingSec = 42,
                    paused = false,
                    onTogglePause = {},
                    onNextPose = {},
                    onStop = {},
                )
            }
        }
    }
}
