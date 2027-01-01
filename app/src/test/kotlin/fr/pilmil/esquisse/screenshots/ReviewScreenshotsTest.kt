package fr.pilmil.esquisse.screenshots

import androidx.compose.foundation.layout.Column
import androidx.compose.material3.Surface
import app.cash.paparazzi.DeviceConfig
import app.cash.paparazzi.Paparazzi
import fr.pilmil.esquisse.ui.EsquisseStationeryTheme
import fr.pilmil.esquisse.ui.FeedbackActions
import org.junit.Rule
import org.junit.Test

class ReviewScreenshotsTest {
    @get:Rule
    val paparazzi = Paparazzi(
        deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "fr", screenHeight = 1100),
        theme = "android:Theme.Material.Light.NoActionBar",
    )

    @Test
    fun actions() {
        paparazzi.snapshot {
            EsquisseStationeryTheme {
                Surface(color = androidx.compose.ui.graphics.Color(0xFFF9F8F6)) {
                    Column {
                        FeedbackActions()
                        FeedbackActions(invitation = true)
                    }
                }
            }
        }
    }
}
