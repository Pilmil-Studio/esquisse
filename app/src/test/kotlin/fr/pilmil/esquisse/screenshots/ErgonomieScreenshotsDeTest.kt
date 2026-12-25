package fr.pilmil.esquisse.screenshots

import app.cash.paparazzi.DeviceConfig
import app.cash.paparazzi.Paparazzi
import org.junit.Rule
import org.junit.Test
import java.util.Locale

class ErgonomieScreenshotsDeTest {

    @get:Rule
    val paparazzi = Paparazzi(
        deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "de", fontScale = 2f),
        theme = "android:Theme.Material.Light.NoActionBar",
        maxPercentDifference = 0.1,
        useDeviceResolution = true,
    )

    init {
        Locale.setDefault(Locale.GERMAN)
    }

    @Test
    fun captureDe2xGalerie() {
        paparazzi.snapshot { PhoneScreenshotFixtures.GallerySnapshot(french = false) }
    }

    @Test
    fun captureDe2xBrosses() {
        paparazzi.snapshot { PhoneScreenshotFixtures.BrushesSnapshot() }
    }

    @Test
    fun captureDe2xCouleurs() {
        paparazzi.snapshot { PhoneScreenshotFixtures.ColorsSnapshot(french = false) }
    }

    @Test
    fun captureDe2xReglages() {
        paparazzi.snapshot { PhoneScreenshotFixtures.SettingsSnapshot() }
    }
}
