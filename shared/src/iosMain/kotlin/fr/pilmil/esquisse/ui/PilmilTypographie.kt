@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class)

package fr.pilmil.esquisse.ui

import androidx.compose.material3.Typography
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.Font
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.platform.Font
import kotlinx.cinterop.readBytes
import platform.Foundation.NSBundle
import platform.Foundation.NSData
import platform.Foundation.dataWithContentsOfFile

// Compose ne voit pas les polices de `UIAppFonts` : on lit les fichiers du paquet (`iosApp/Esquisse/Polices`).
private fun bundledFont(file: String, weight: FontWeight): Font {
    val path = checkNotNull(NSBundle.mainBundle.pathForResource(file, ofType = "ttf")) { "Police absente : $file" }
    val data = checkNotNull(NSData.dataWithContentsOfFile(path)) { "Police illisible : $file" }
    val bytes = checkNotNull(data.bytes).readBytes(data.length.toInt())
    return Font(identity = file, data = bytes, weight = weight)
}

private val PilmilSerif by lazy {
    FontFamily(bundledFont("Fraunces-SemiBold", FontWeight.SemiBold))
}

private val PilmilSans by lazy {
    FontFamily(
        bundledFont("IBMPlexSans-Regular", FontWeight.Normal),
        bundledFont("IBMPlexSans-SemiBold", FontWeight.SemiBold),
    )
}

internal val PilmilMono by lazy {
    FontFamily(bundledFont("IBMPlexMono-Regular", FontWeight.Normal))
}

/** Sans partout, serif pour les titres d'écran. */
internal val PilmilTypography by lazy {
    val base = Typography()
    fun TextStyle.sans() = copy(fontFamily = PilmilSans)
    fun TextStyle.serif() = copy(fontFamily = PilmilSerif, fontWeight = FontWeight.SemiBold)
    Typography(
        displayLarge = base.displayLarge.serif(),
        displayMedium = base.displayMedium.serif(),
        displaySmall = base.displaySmall.serif(),
        headlineLarge = base.headlineLarge.serif(),
        headlineMedium = base.headlineMedium.serif(),
        headlineSmall = base.headlineSmall.serif(),
        titleLarge = base.titleLarge.sans(),
        titleMedium = base.titleMedium.sans(),
        titleSmall = base.titleSmall.sans(),
        bodyLarge = base.bodyLarge.sans(),
        bodyMedium = base.bodyMedium.sans(),
        bodySmall = base.bodySmall.sans(),
        labelLarge = base.labelLarge.sans(),
        labelMedium = base.labelMedium.sans(),
        labelSmall = base.labelSmall.sans(),
    )
}
