package fr.pilmil.esquisse.screenshots

import android.graphics.Bitmap
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import app.cash.paparazzi.DeviceConfig
import app.cash.paparazzi.Paparazzi
import fr.pilmil.esquisse.reference.ReferenceState
import fr.pilmil.esquisse.ui.EsquisseStationeryTheme
import fr.pilmil.esquisse.ui.EsquisseStudioTheme
import fr.pilmil.esquisse.ui.ReferenceGrid
import fr.pilmil.esquisse.ui.ReferenceOverlay
import org.junit.Rule
import org.junit.Test

/** Planche de références et planche contact, avec des aplats fabriqués à la place des photos. */
class PlancheScreenshotsTest {
    @get:Rule
    val paparazzi = Paparazzi(
        deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "fr", fontScale = 1f),
        theme = "android:Theme.Material.Light.NoActionBar",
        maxPercentDifference = 0.1,
        useDeviceResolution = true,
    )

    private fun flat(width: Int, height: Int, argb: Int): Bitmap =
        Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888).apply { eraseColor(argb) }

    private val images by lazy {
        listOf(
            flat(400, 300, 0xFF1F4E79.toInt()),
            flat(300, 400, 0xFFB24C3D.toInt()),
            flat(400, 400, 0xFFD9A441.toInt()),
        )
    }

    @Test
    fun board_in_reference_window() {
        paparazzi.snapshot {
            EsquisseStudioTheme {
                Box(Modifier.fillMaxSize()) {
                    ReferenceOverlay(
                        bitmap = images[0],
                        state = ReferenceState(
                            0.1f, 0.2f, 0.7f,
                            images = listOf("reference.jpg", "reference-2.jpg", "reference-3.jpg"),
                            board = true,
                        ),
                        screenW = 1080f,
                        screenH = 2340f,
                        drawingFade = { 1f },
                        onCommit = {},
                        onColorPicked = { _, _, _ -> },
                        onClose = {},
                        boardContent = { ReferenceGrid(images, images.size, onPick = {}, modifier = Modifier.fillMaxSize()) },
                    )
                }
            }
        }
    }

    @Test
    fun contact_sheet_light() {
        paparazzi.snapshot {
            EsquisseStationeryTheme {
                Surface(color = MaterialTheme.colorScheme.surface) {
                    ReferenceGrid(
                        images, images.size, onPick = {}, modifier = Modifier.fillMaxWidth().padding(16.dp),
                        label = { "${it + 1} · 1 min" },
                    )
                }
            }
        }
    }
}
