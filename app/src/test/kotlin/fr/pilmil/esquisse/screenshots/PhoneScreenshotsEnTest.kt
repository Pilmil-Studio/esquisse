package fr.pilmil.esquisse.screenshots

import app.cash.paparazzi.DeviceConfig
import app.cash.paparazzi.Paparazzi
import org.junit.Rule
import org.junit.Test
import java.util.Locale

class PhoneScreenshotsEnTest {

    @get:Rule
    val paparazzi = Paparazzi(
        deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "en"),
        theme = "android:Theme.Material.Light.NoActionBar",
        maxPercentDifference = 0.1,
        useDeviceResolution = true,
    )

    init {
        Locale.setDefault(Locale.ENGLISH)
    }

    @Test
    fun capture1Gallery() {
        paparazzi.snapshot { PhoneScreenshotFixtures.GallerySnapshot(french = false) }
    }

    @Test
    fun capture2Welcome() {
        paparazzi.snapshot { PhoneScreenshotFixtures.OnboardingSnapshot() }
    }

    @Test
    fun capture3Brushes() {
        paparazzi.snapshot { PhoneScreenshotFixtures.BrushesSnapshot() }
    }

    @Test
    fun capture4Colors() {
        paparazzi.snapshot { PhoneScreenshotFixtures.ColorsSnapshot(french = false) }
    }
}
