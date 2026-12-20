@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class)

package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.interop.UIKitView
import androidx.compose.ui.window.ComposeUIViewController
import platform.UIKit.UIView
import platform.UIKit.UIViewController

/**
 * Point d'entrée Compose Multiplatform pour iOS / iPadOS.
 * Reçoit la fabrique de la vue Metal native (`MetalCanvasView` côté Swift) afin de l'intégrer
 * via `UIKitView` sous la surcouche d'interface Compose.
 */
fun MainViewController(
    createMetalCanvasView: () -> UIView,
): UIViewController = ComposeUIViewController {
    EsquisseIosRoot(createMetalCanvasView = createMetalCanvasView)
}

@Composable
fun EsquisseIosRoot(
    createMetalCanvasView: () -> UIView,
) {
    Box(modifier = Modifier.fillMaxSize()) {
        UIKitView(
            factory = createMetalCanvasView,
            modifier = Modifier.fillMaxSize(),
        )
    }
}
