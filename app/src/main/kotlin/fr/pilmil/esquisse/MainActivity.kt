package fr.pilmil.esquisse

import android.content.Context
import android.os.Bundle
import android.os.Process
import android.os.SystemClock
import android.util.Log
import android.view.Choreographer
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.DeviceProfile
import fr.pilmil.esquisse.prefs.AppLocaleManager
import fr.pilmil.esquisse.ui.EsquisseApp
import fr.pilmil.esquisse.ui.EsquisseSplashOverlay

private fun logSplashTiming(label: String) {
    val now = SystemClock.elapsedRealtime()
    val sinceProc = now - Process.getStartElapsedRealtime()
    Log.i("EsqSplashDiag", "+${sinceProc}ms $label")
}

/**
 * Activité principale d'Esquisse.
 */
class MainActivity : ComponentActivity() {

    private var canvasViewRef: EsquisseCanvasView? = null
    private var loggedCompose = false

    override fun attachBaseContext(newBase: Context) {
        logSplashTiming("attachBaseContext.start")
        val wrapped = AppLocaleManager.wrapContext(newBase)
        logSplashTiming("attachBaseContext.afterWrap")
        super.attachBaseContext(wrapped)
        logSplashTiming("attachBaseContext.afterSuper")
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        logSplashTiming("onCreate.start")
        super.onCreate(savedInstanceState)
        logSplashTiming("onCreate.afterSuper")
        enableEdgeToEdge()
        logSplashTiming("onCreate.afterEdgeToEdge")
        // Classe de l'appareil (évolution 17) : une fois, sur un thread de fond ; modeste en attendant.
        DeviceProfile.startResolve(this)
        val launchNewSketch = intent?.action == ACTION_NEW_SKETCH
        logSplashTiming("onCreate.beforeSetContent")
        setContent {
            if (!loggedCompose) logSplashTiming("setContent.composeStart")
            MaterialTheme {
                if (!loggedCompose) logSplashTiming("setContent.insideMaterialTheme")
                var showSplash by rememberSaveable { mutableStateOf(true) }
                var mountApp by remember { mutableStateOf(!showSplash) }
                Box(modifier = Modifier.fillMaxSize()) {
                    if (mountApp) {
                        logSplashTiming("setContent.mountAppCompose")
                        EsquisseApp(
                            launchNewSketch = launchNewSketch,
                            onCanvasCreated = { canvasViewRef = it },
                        )
                    }
                    if (showSplash) {
                        EsquisseSplashOverlay(
                            onAnimationSettled = {
                                logSplashTiming("splash.onAnimationSettled")
                                mountApp = true
                            },
                            onFinished = {
                                logSplashTiming("splash.onFinished")
                                showSplash = false
                            },
                        )
                    }
                }
                SideEffect {
                    if (!loggedCompose) {
                        loggedCompose = true
                        logSplashTiming("setContent.firstSideEffect")
                    }
                }
            }
        }
        logSplashTiming("onCreate.afterSetContent")
        Choreographer.getInstance().postFrameCallback {
            logSplashTiming("choreographer.frame1Callback")
        }
    }

    override fun onResume() {
        logSplashTiming("onResume.start")
        super.onResume()
        logSplashTiming("onResume.end")
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        logSplashTiming("onWindowFocusChanged($hasFocus)")
    }

    override fun onTrimMemory(level: Int) {
        super.onTrimMemory(level)
        canvasViewRef?.onHostTrimMemory(level)
    }

    companion object {
        const val ACTION_NEW_SKETCH = "fr.pilmil.esquisse.ACTION_NEW_SKETCH"
        init {
            logSplashTiming("MainActivity.<clinit>")
        }
    }
}
