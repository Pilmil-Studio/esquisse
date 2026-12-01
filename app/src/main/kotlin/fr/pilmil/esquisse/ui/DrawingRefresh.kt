package fr.pilmil.esquisse.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp

/**
 * Redessine la fenêtre à chaque image tant qu'un trait est en cours, sur un carré de 1 dp (alpha 1 ou 2 / 255).
 *
 * Sur SM-T510, le trait de la couche front cessait d'apparaître dès que les barres avaient fini de s'effacer, alors
 * que le moteur continuait de le dessiner : plus rien dans la fenêtre ne demandait de nouvelle image à l'écran.
 * Un carré de 1 dp suffit à déclencher la transaction fenêtre sous Android 11 sans recomposer la toile ni la teinter ;
 * l'état n'est lu qu'en phase de dessin (aucune recomposition par image).
 */
@Composable
internal fun DrawingRefresh(active: () -> Boolean) {
    if (!active()) return
    var frame by remember { mutableIntStateOf(0) }
    LaunchedEffect(Unit) {
        while (true) {
            withFrameNanos { }
            frame++
        }
    }
    Canvas(modifier = Modifier.size(1.dp)) {
        drawRect(Color.Black, alpha = if (frame and 1 == 0) 1f / 255f else 2f / 255f)
    }
}
