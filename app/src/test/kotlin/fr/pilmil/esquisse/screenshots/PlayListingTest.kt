package fr.pilmil.esquisse.screenshots

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Text
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.cash.paparazzi.DeviceConfig
import app.cash.paparazzi.Paparazzi
import org.junit.Rule
import org.junit.Test
import java.util.Locale

class PlayListingTest {
    @get:Rule
    val paparazzi = Paparazzi(
        deviceConfig = DeviceConfig.PIXEL_5,
        theme = "android:Theme.Material.Light.NoActionBar",
        useDeviceResolution = true,
    )

    @Test
    fun captures() {
        val requested = System.getenv("ESQUISSE_PLAY_CAPTURES") ?: return
        val previous = Locale.getDefault()
        try {
            captions.filterKeys { requested == "all" || it in requested.split(",") }.forEach { (tag, labels) ->
                Locale.setDefault(Locale.forLanguageTag(tag))
                val locale = when (tag) {
                    "id" -> "in"
                    "zh-TW", "zh-CN", "pt-BR" -> tag.replace("-", "-r")
                    else -> tag.substringBefore("-")
                }
                render(tag, locale, labels, false)
                render(tag, locale, labels, true)
            }
        } finally {
            Locale.setDefault(previous)
        }
    }

    private fun render(tag: String, locale: String, labels: List<String>, tablet: Boolean) {
        val width = if (tablet) 1920 else 1080
        val height = if (tablet) 2560 else 1920
        val device = if (tablet) "tenInchScreenshots" else "phoneScreenshots"
        paparazzi.unsafeUpdateConfig(
            deviceConfig = DeviceConfig.PIXEL_5.copy(locale = locale, screenWidth = width, screenHeight = height),
        )
        labels.take(3).forEachIndexed { index, label ->
            paparazzi.snapshot(name = "${tag}_${device}_${index + 1}") {
                Column(Modifier.fillMaxSize().background(Color(0xFF111110))) {
                    Text(
                        label,
                        modifier = Modifier.fillMaxWidth().padding(20.dp),
                        fontSize = if (tablet) 32.sp else 22.sp,
                        fontWeight = FontWeight.Bold,
                        color = Color(0xFFF2F0EB),
                    )
                    when (index) {
                        0 -> PhoneScreenshotFixtures.BrushesSnapshot()
                        1 -> PhoneScreenshotFixtures.ColorsSnapshot(french = false, paletteName = labels.last())
                        else -> PhoneScreenshotFixtures.OnboardingSnapshot()
                    }
                }
            }
        }
    }

    private val captions = mapOf(
        "de-DE" to listOf("Finde deinen Pinsel", "Mische eigene Farben", "Mit Finger oder Stift", "Erde und Ocker"),
        "es-ES" to listOf("Elige tu pincel", "Crea tu paleta", "Dibuja con el dedo o el lápiz", "Tierra y ocre"),
        "it-IT" to listOf("Scegli il pennello", "Crea la tua tavolozza", "Disegna con il dito o la penna", "Terra e ocra"),
        "nl-NL" to listOf("Kies je penseel", "Maak je eigen palet", "Teken met je vinger of pen", "Aarde en oker"),
        "pl-PL" to listOf("Wybierz pędzel", "Stwórz własną paletę", "Rysuj palcem lub rysikiem", "Ziemia i ochra"),
        "uk" to listOf("Виберіть пензель", "Створіть власну палітру", "Малюйте пальцем або стилусом", "Земля й охра"),
        "pt-BR" to listOf("Escolha o pincel", "Crie sua paleta", "Desenhe com o dedo ou a caneta", "Terra e ocre"),
        "id" to listOf("Pilih kuas", "Buat palet sendiri", "Gambar dengan jari atau stilus", "Tanah dan oker"),
        "ja-JP" to listOf("ブラシを選ぶ", "自分だけのパレットを作る", "指でもペンでも描ける", "土色と黄土色"),
        "ko-KR" to listOf("브러시 선택하기", "나만의 팔레트 만들기", "손가락이나 펜으로 그리기", "흙빛과 황토색"),
        "zh-CN" to listOf("选择画笔", "创建自己的调色板", "用手指或触控笔绘画", "大地色与赭色"),
        "zh-TW" to listOf("選擇畫筆", "建立自己的調色盤", "用手指或觸控筆繪圖", "大地色與赭色"),
    )
}
