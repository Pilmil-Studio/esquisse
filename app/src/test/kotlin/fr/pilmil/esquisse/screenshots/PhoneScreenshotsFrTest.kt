package fr.pilmil.esquisse.screenshots

import app.cash.paparazzi.DeviceConfig
import app.cash.paparazzi.Paparazzi
import org.junit.Rule
import org.junit.Test
import java.util.Locale

class PhoneScreenshotsFrTest {

    @get:Rule
    val paparazzi = Paparazzi(
        deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "fr"),
        theme = "android:Theme.Material.Light.NoActionBar",
        maxPercentDifference = 0.1,
        useDeviceResolution = true,
    )

    init {
        Locale.setDefault(Locale.FRENCH)
    }

    @Test
    fun capture1Galerie() {
        paparazzi.snapshot { PhoneScreenshotFixtures.GallerySnapshot(french = true) }
    }

    @Test
    fun capture2Bienvenue() {
        paparazzi.snapshot { PhoneScreenshotFixtures.OnboardingSnapshot() }
    }

    @Test
    fun capture3Brosses() {
        paparazzi.snapshot { PhoneScreenshotFixtures.BrushesSnapshot() }
    }

    @Test
    fun capture4Couleurs() {
        paparazzi.snapshot { PhoneScreenshotFixtures.ColorsSnapshot(french = true) }
    }
}
