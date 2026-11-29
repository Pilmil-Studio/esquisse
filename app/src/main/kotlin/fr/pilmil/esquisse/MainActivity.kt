package fr.pilmil.esquisse

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.material3.MaterialTheme
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.ui.SketchScreen
import java.io.File

/**
 * Activité principale d'Esquisse.
 */
class MainActivity : ComponentActivity() {

    private var canvasViewRef: EsquisseCanvasView? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        val defaultDocDir = File(filesDir, "carnets/carnet-1/feuillet-1").absolutePath
        setContent {
            MaterialTheme {
                SketchScreen(
                    documentDir = defaultDocDir,
                    onCanvasCreated = { canvasViewRef = it },
                )
            }
        }
    }

    override fun onTrimMemory(level: Int) {
        super.onTrimMemory(level)
        canvasViewRef?.onHostTrimMemory(level)
    }
}
