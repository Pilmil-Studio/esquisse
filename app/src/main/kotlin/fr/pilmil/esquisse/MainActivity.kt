package fr.pilmil.esquisse

import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.net.Uri
import android.os.Bundle
import android.os.Process
import android.os.SystemClock
import android.util.Log
import android.view.ViewGroup
import android.widget.FrameLayout
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.enableEdgeToEdge
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.platform.ViewCompositionStrategy
import androidx.core.os.BundleCompat
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.engine.DeviceProfile
import fr.pilmil.esquisse.library.ExternalImageIntent
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.prefs.AppLocaleManager
import fr.pilmil.esquisse.prefs.UserPreferencesStore
import fr.pilmil.esquisse.ui.EsquisseApp
import fr.pilmil.esquisse.ui.SplashOverlayView
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch

/**
 * Activité principale d'Esquisse.
 */
class MainActivity : ComponentActivity() {
    override fun onStart() {
        super.onStart()
        fr.pilmil.esquisse.feedback.ReviewPrompt.visit(this)
    }


    private var canvasViewRef: EsquisseCanvasView? = null
    private val startupScope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private var splashDone = false
    private var appMounted = false
    private var rootLayout: FrameLayout? = null
    private var splashView: SplashOverlayView? = null
    private var externalSplashActive by mutableStateOf(true)
    private var pendingExternalImageUri by mutableStateOf<Uri?>(null)

    override fun attachBaseContext(newBase: Context) {
        super.attachBaseContext(AppLocaleManager.wrapContext(newBase))
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        if (BuildConfig.DIAGNOSTIC_LOGS) {
            val ms = SystemClock.elapsedRealtime() - Process.getStartElapsedRealtime()
            Log.i("EsqStart", "+${ms}ms MainActivity.onCreate")
        }
        super.onCreate(savedInstanceState)
        val lightBar = SystemBarStyle.light(Color.TRANSPARENT, Color.TRANSPARENT)
        enableEdgeToEdge(statusBarStyle = lightBar, navigationBarStyle = lightBar)

        val launchNewSketch = intent?.action == ACTION_NEW_SKETCH
        // L'intention survit à la recréation de l'activité et à la réouverture depuis les applis récentes : ne pas réimporter.
        val fromHistory = (intent?.flags ?: 0) and Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY != 0
        pendingExternalImageUri = when {
            savedInstanceState != null -> BundleCompat.getParcelable(savedInstanceState, STATE_EXTERNAL_IMAGE, Uri::class.java)
            fromHistory -> null
            else -> ExternalImageIntent.extractImageUri(intent)
        }
        splashDone = savedInstanceState?.getBoolean(STATE_SPLASH_DONE) == true
        externalSplashActive = !splashDone

        // Classe de l'appareil (évolution 17) : une fois, sur un thread de fond ; modeste en attendant.
        DeviceProfile.startResolve(this)
        // Préchauffe préférences DataStore et index des carnets en IO pendant l'animation du splash.
        val appContext = applicationContext
        startupScope.launch {
            runCatching { UserPreferencesStore(appContext).preferencesFlow.first() }
            runCatching { LibraryRepository(appContext.filesDir).listCarnets() }
            if (launchNewSketch) {
                runCatching { System.loadLibrary("esquisse") }
            }
        }

        val container = FrameLayout(this)
        rootLayout = container
        setContentView(container)

        if (splashDone) {
            mountComposeApp(launchNewSketch)
        } else {
            val overlay = SplashOverlayView(
                context = this,
                onAnimationSettled = { mountComposeApp(launchNewSketch) },
                onFinished = {
                    splashDone = true
                    externalSplashActive = false
                    val view = splashView
                    splashView = null
                    if (view != null) {
                        container.removeView(view)
                    }
                },
            )
            splashView = overlay
            container.addView(
                overlay,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT,
                ),
            )
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        ExternalImageIntent.extractImageUri(intent)?.let { pendingExternalImageUri = it }
    }

    private fun mountComposeApp(launchNewSketch: Boolean) {
        if (appMounted || isFinishing || isDestroyed) return
        appMounted = true
        val container = rootLayout ?: return
        val composeView = ComposeView(this).apply {
            setViewCompositionStrategy(ViewCompositionStrategy.DisposeOnViewTreeLifecycleDestroyed)
            setContent {
                MaterialTheme {
                    EsquisseApp(
                        launchNewSketch = launchNewSketch,
                        externalImageUri = pendingExternalImageUri,
                        onExternalImageConsumed = { pendingExternalImageUri = null },
                        onCanvasCreated = { canvasViewRef = it },
                        showOpeningVeil = false,
                        externalSplashActive = externalSplashActive,
                        onInitialScreenReady = {
                            if (BuildConfig.DIAGNOSTIC_LOGS) {
                                val ms = SystemClock.elapsedRealtime() - Process.getStartElapsedRealtime()
                                Log.i("EsqStart", "+${ms}ms app.initialScreenReady")
                            }
                            splashView?.markAppReady()
                        },
                    )
                }
            }
        }
        container.addView(
            composeView,
            0,
            FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT,
            ),
        )
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        outState.putBoolean(STATE_SPLASH_DONE, splashDone)
        outState.putParcelable(STATE_EXTERNAL_IMAGE, pendingExternalImageUri)
    }

    override fun onDestroy() {
        startupScope.cancel()
        super.onDestroy()
    }

    override fun onTrimMemory(level: Int) {
        super.onTrimMemory(level)
        canvasViewRef?.onHostTrimMemory(level)
    }

    companion object {
        const val ACTION_NEW_SKETCH = "fr.pilmil.esquisse.ACTION_NEW_SKETCH"
        private const val STATE_SPLASH_DONE = "esquisse_splash_done"
        private const val STATE_EXTERNAL_IMAGE = "esquisse_external_image"
    }
}
