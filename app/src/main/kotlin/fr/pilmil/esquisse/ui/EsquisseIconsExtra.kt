package fr.pilmil.esquisse.ui

import androidx.compose.material.icons.Icons
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.addPathNodes
import androidx.compose.ui.unit.dp

/**
 * Icônes Material ajoutées pour les retours d'essai de décembre 2026 (hors `material-icons-core`), décrites par leur
 * chemin SVG d'origine (24 × 24).
 */
private fun svgIcon(name: String, pathData: String): ImageVector = ImageVector.Builder(
    name = name,
    defaultWidth = 24.dp,
    defaultHeight = 24.dp,
    viewportWidth = 24f,
    viewportHeight = 24f,
).addPath(pathData = addPathNodes(pathData), fill = SolidColor(Color.Black)).build()

private val iconCache = HashMap<String, ImageVector>()

private fun cached(name: String, pathData: String): ImageVector = iconCache.getOrPut(name) { svgIcon(name, pathData) }

val Icons.Filled.Save: ImageVector
    get() = cached(
        "Filled.Save",
        "M17 3H5c-1.11 0-2 .9-2 2v14c0 1.1.89 2 2 2h14c1.1 0 2-.9 2-2V7l-4-4zm-5 16c-1.66 0-3-1.34-3-3s1.34-3 3-3 3 " +
            "1.34 3 3-1.34 3-3 3zm3-10H5V5h10v4z",
    )

val Icons.Filled.Apps: ImageVector
    get() = cached(
        "Filled.Apps",
        "M4 8h4V4H4v4zm6 12h4v-4h-4v4zm-6 0h4v-4H4v4zm0-6h4v-4H4v4zm6 0h4v-4h-4v4zm6-10v4h4V4h-4zm-6 4h4V4h-4v4zm6 " +
            "6h4v-4h-4v4zm0 6h4v-4h-4v4z",
    )

val Icons.Filled.AccountTree: ImageVector
    get() = cached("Filled.AccountTree", "M22 11V3h-7v3H9V3H2v8h7V8h2v10h4v3h7v-8h-7v3h-2V8h2v3z")

val Icons.Filled.Dashboard: ImageVector
    get() = cached("Filled.Dashboard", "M3 13h8V3H3v10zm0 8h8v-6H3v6zm10 0h8V11h-8v10zm0-18v6h8V3h-8z")

val Icons.Filled.CallSplit: ImageVector
    get() = cached(
        "Filled.CallSplit",
        "M14 4l2.29 2.29-2.88 2.88 1.42 1.42 2.88-2.88L20 10V4zm-4 0H4v6l2.29-2.29 4.71 4.7V20h2v-8.41l-5.29-5.3z",
    )

val Icons.Filled.Straighten: ImageVector
    get() = cached(
        "Filled.Straighten",
        "M21 6H3c-1.1 0-2 .9-2 2v8c0 1.1.9 2 2 2h18c1.1 0 2-.9 2-2V8c0-1.1-.9-2-2-2zm0 10H3V8h2v4h2V8h2v4h2V8h2v4h2V8h2v4h2V8h2v8z",
    )

val Icons.Filled.Sort: ImageVector
    get() = cached("Filled.Sort", "M3 18h6v-2H3v2zM3 6v2h18V6H3zm0 7h12v-2H3v2z")

val Icons.Filled.Pause: ImageVector
    get() = cached("Filled.Pause", "M6 19h4V5H6v14zm8-14v14h4V5h-4z")

val Icons.Filled.Compare: ImageVector
    get() = cached(
        "Filled.Compare",
        "M10 3H5c-1.1 0-2 .9-2 2v14c0 1.1.9 2 2 2h5v2h2V1h-2v2zm0 15H5l5-6v6zm9-15h-5v2h5v13l-5-6v9h5c1.1 0 2-.9 2-2V5c0-1.1-.9-2-2-2z",
    )

val Icons.Filled.Texture: ImageVector
    get() = cached(
        "Filled.Texture",
        "M19.51 3.08L3.08 19.51c.09.34.27.65.51.9.25.24.56.42.9.51L20.93 4.49c-.19-.69-.73-1.23-1.42-1.41zM11.88 3L3 " +
            "11.88v2.83L14.71 3h-2.83zM5 3c-1.1 0-2 .9-2 2v2l4-4H5zm14 18c.55 0 1.05-.22 1.41-.59.37-.36.59-.86.59-1.41v-2l-4 " +
            "4h2zm-9.71 0h2.83L21 12.12V9.29L9.29 21z",
    )

val Icons.Filled.Swipe: ImageVector
    get() = cached(
        "Filled.Swipe",
        "M18.89 6.08C17.05 4.15 14.6 3 12 3S6.95 4.15 5.11 6.08L4 5v4h4L6.53 7.53C8.05 5.95 9.97 5 12 5s3.95.95 5.47 " +
            "2.53L16 9h4V5l-1.11 1.08zM12 9c-1.1 0-2 .9-2 2v4.17l-.91-.91c-.76-.76-2-.76-2.76 0-.76.76-.76 2 0 2.76L10.66 " +
            "21.4c.39.38.9.6 1.45.6H17c1.1 0 2-.9 2-2v-4.18c0-1.02-.77-1.86-1.77-1.97L14 13.5V11c0-1.1-.9-2-2-2z",
    )

val Icons.Filled.Fullscreen: ImageVector
    get() = cached(
        "Filled.Fullscreen",
        "M7 14H5v5h5v-2H7v-3zm-2-4h2V7h3V5H5v5zm12 7h-3v2h5v-5h-2v3zM14 5v2h3v3h2V5h-5z",
    )

val Icons.Filled.FullscreenExit: ImageVector
    get() = cached(
        "Filled.FullscreenExit",
        "M5 16h3v3h2v-5H5v2zm3-8H5v2h5V5H8v3zm6 11h2v-3h3v-2h-5v5zm2-11V5h-2v5h5V8h-3z",
    )
