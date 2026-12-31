package fr.pilmil.esquisse.screenshots

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.padding
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import app.cash.paparazzi.DeviceConfig
import app.cash.paparazzi.Paparazzi
import fr.pilmil.esquisse.brush.BrushFilterModel
import fr.pilmil.esquisse.color.GamutMaskPreset
import fr.pilmil.esquisse.color.GamutMaskSpec
import fr.pilmil.esquisse.engine.DeviceClass
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.ui.BrushPopover
import fr.pilmil.esquisse.ui.ColorPopover
import fr.pilmil.esquisse.ui.EsquisseColors
import fr.pilmil.esquisse.ui.EsquisseStationeryTheme
import fr.pilmil.esquisse.ui.EsquisseStudioTheme
import org.junit.Rule
import org.junit.Test
import java.util.Locale

class EtatArtScreenshotsTest {

    @get:Rule
    val paparazzi = Paparazzi(
        deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "fr", fontScale = 1f),
        theme = "android:Theme.Material.NoActionBar",
        maxPercentDifference = 0.1,
        useDeviceResolution = true,
    )

    private val favoriteKeys = setOf(
        BrushFilterModel.presetKey(EsquisseConstants.BRUSH_PENCIL),
        BrushFilterModel.extendedKey("atelier_reed_pen"),
    )
    private val recentKeys = listOf(
        BrushFilterModel.presetKey(EsquisseConstants.BRUSH_CHARCOAL),
        BrushFilterModel.presetKey(EsquisseConstants.BRUSH_PENCIL),
    )

    @Test
    fun colorPopover_gamut_studio_fr() {
        Locale.setDefault(Locale.FRENCH)
        paparazzi.snapshot {
            EsquisseStudioTheme {
                Box(Modifier.background(EsquisseColors.StudioWorkspaceBg).padding(12.dp)) {
                    ColorPopover(
                        currentColorArgb = 0xFF2B6CB0.toInt(),
                        previousColorArgb = 0xFFD97706.toInt(),
                        recentColors = listOf(0xFF2B6CB0.toInt(), 0xFFD97706.toInt(), 0xFF1F2937.toInt()),
                        onColorPreview = {},
                        onColorCommitted = {},
                        initialGamutMask = GamutMaskSpec(GamutMaskPreset.ATMOSPHERIC_TRIAD, 25f, true),
                    )
                }
            }
        }
    }

    @Test
    fun colorPopover_gamut_de_2x() {
        Locale.setDefault(Locale.GERMAN)
        paparazzi.unsafeUpdateConfig(deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "de", fontScale = 2f))
        paparazzi.snapshot {
            EsquisseStationeryTheme {
                Box(Modifier.background(EsquisseColors.StationeryBg).padding(12.dp)) {
                    ColorPopover(
                        currentColorArgb = 0xFF2B6CB0.toInt(),
                        previousColorArgb = 0xFFD97706.toInt(),
                        recentColors = listOf(0xFF2B6CB0.toInt(), 0xFFD97706.toInt()),
                        onColorPreview = {},
                        onColorCommitted = {},
                        initialGamutMask = GamutMaskSpec(GamutMaskPreset.ATMOSPHERIC_TRIAD, 25f, true),
                    )
                }
            }
        }
    }

    @Test
    fun brushPopover_search_atelier_fr() {
        Locale.setDefault(Locale.FRENCH)
        paparazzi.snapshot {
            EsquisseStudioTheme {
                Box(Modifier.background(EsquisseColors.StudioWorkspaceBg).padding(12.dp)) {
                    BrushPopover(
                        selectedBrushId = EsquisseConstants.BRUSH_PENCIL,
                        selectedCustomBrushId = null,
                        isEraserActive = false,
                        previewColorArgb = 0xFF1E1E20.toInt(),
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
                        deviceClass = DeviceClass.STANDARD,
                        favoriteBrushKeys = favoriteKeys,
                        recentBrushKeys = recentKeys,
                        onToggleFavoriteBrush = {},
                    )
                }
            }
        }
    }

    @Test
    fun brushPopover_search_de_2x() {
        Locale.setDefault(Locale.GERMAN)
        paparazzi.unsafeUpdateConfig(deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "de", fontScale = 2f))
        paparazzi.snapshot {
            EsquisseStationeryTheme {
                Box(Modifier.background(EsquisseColors.StationeryBg).padding(12.dp)) {
                    BrushPopover(
                        selectedBrushId = EsquisseConstants.BRUSH_PENCIL,
                        selectedCustomBrushId = null,
                        isEraserActive = false,
                        previewColorArgb = 0xFF1E1E20.toInt(),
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
                        deviceClass = DeviceClass.STANDARD,
                        favoriteBrushKeys = favoriteKeys,
                        recentBrushKeys = recentKeys,
                        onToggleFavoriteBrush = {},
                    )
                }
            }
        }
    }
}
