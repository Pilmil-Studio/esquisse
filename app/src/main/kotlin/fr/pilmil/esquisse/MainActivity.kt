package fr.pilmil.esquisse

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.material3.MaterialTheme
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.DeviceProfile
import fr.pilmil.esquisse.ui.EsquisseApp

/**
 * Activité principale d'Esquisse.
 */
class MainActivity : ComponentActivity() {

    private var canvasViewRef: EsquisseCanvasView? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        // Classe de l'appareil (évolution 17) : une fois, sur un thread de fond ; modeste en attendant.
        DeviceProfile.startResolve(this)
        val launchNewSketch = intent?.action == ACTION_NEW_SKETCH
        setContent {
            MaterialTheme {
                EsquisseApp(
                    launchNewSketch = launchNewSketch,
                    onCanvasCreated = { canvasViewRef = it },
                )
            }
        }
    }

    override fun onTrimMemory(level: Int) {
        super.onTrimMemory(level)
        canvasViewRef?.onHostTrimMemory(level)
    }

    companion object {
        const val ACTION_NEW_SKETCH = "fr.pilmil.esquisse.ACTION_NEW_SKETCH"
    }
}
