package fr.pilmil.esquisse.canvas

import android.content.ComponentCallbacks2
import android.content.Context
import android.graphics.Bitmap
import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.EGLContext
import android.opengl.GLES20
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.Choreographer
import android.view.MotionEvent
import android.view.PixelCopy
import android.view.Surface
import android.view.SurfaceHolder
import android.view.SurfaceView
import androidx.compose.runtime.Composable
import androidx.compose.runtime.key
import androidx.compose.ui.Modifier
import androidx.compose.ui.viewinterop.AndroidView
import androidx.graphics.lowlatency.BufferInfo
import androidx.graphics.lowlatency.GLFrontBufferedRenderer
import androidx.graphics.opengl.GLRenderer
import androidx.graphics.opengl.egl.EGLManager
import androidx.graphics.opengl.egl.EGLSpec
import androidx.input.motionprediction.MotionEventPredictor
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import fr.pilmil.esquisse.BuildConfig
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.BrushDynamics
import fr.pilmil.esquisse.engine.BrushOverrides
import fr.pilmil.esquisse.engine.BrushTipBitmap
import fr.pilmil.esquisse.engine.CloneSourceMode
import fr.pilmil.esquisse.engine.GridSnap
import fr.pilmil.esquisse.engine.DeviceClass
import fr.pilmil.esquisse.engine.DeviceClassifier
import fr.pilmil.esquisse.engine.DeviceProfile
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.engine.ProvenanceSummary
import fr.pilmil.esquisse.engine.RawSampleBuffer
import fr.pilmil.esquisse.input.GestureArbiter
import fr.pilmil.esquisse.input.GestureEvent
import fr.pilmil.esquisse.input.EdgeRect
import fr.pilmil.esquisse.input.EdgeSwipeDetector
import fr.pilmil.esquisse.input.edgeExclusionRects
import fr.pilmil.esquisse.input.InteractionMode
import fr.pilmil.esquisse.input.DisplayResampler
import fr.pilmil.esquisse.input.TipPredictor
import fr.pilmil.esquisse.input.MotionEventConverter
import fr.pilmil.esquisse.prefs.BrushTipStore
import fr.pilmil.esquisse.prefs.QuickGesture
import fr.pilmil.esquisse.input.PointerTool
import fr.pilmil.esquisse.input.PressureCurve
import fr.pilmil.esquisse.prefs.GestureProfiles
import fr.pilmil.esquisse.input.TouchAction
import fr.pilmil.esquisse.input.ViewTransform
import fr.pilmil.esquisse.library.ThumbnailService
import fr.pilmil.esquisse.library.ViewRestore
import java.io.File
import java.nio.ByteBuffer
import java.util.concurrent.ConcurrentLinkedQueue
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.roundToInt

/**
 * Spécification EGL demandant un contexte OpenGL ES 3.0 avec repli sur EGLSpec.V14.
 */
private object Gles3EglSpec : EGLSpec by EGLSpec.V14 {
    private const val EGL_CONTEXT_CLIENT_VERSION = 0x3098
    private val gles3Attributes = intArrayOf(
        EGL_CONTEXT_CLIENT_VERSION,
        3,
        EGL14.EGL_NONE,
    )

    override fun eglCreateContext(config: EGLConfig): EGLContext {
        val display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
        val ctx = EGL14.eglCreateContext(
            display,
            config,
            EGL14.EGL_NO_CONTEXT,
            gles3Attributes,
            0,
        )
        return if (ctx != null && ctx != EGL14.EGL_NO_CONTEXT) {
            ctx
        } else {
            EGLSpec.V14.eglCreateContext(config)
        }
    }
}

/**
 * Lot réutilisable d'échantillons transmis au thread GL sans allocation par événement.
 */
class StrokeRenderBatch {
    var isBegin: Boolean = false
    var isEnd: Boolean = false
    var isCancel: Boolean = false

    /** -1 : aucune ; 0 / 1 : retire / pose la contrainte (second doigt) sur la forme QuickShape en cours. */
    var constrainCmd: Int = -1
    var processed: Boolean = false
    var hasPredictionUpdate: Boolean = false

    var brush: Int = EsquisseConstants.BRUSH_PENCIL
    var brushOverrides: BrushOverrides? = null
    var brushDynamics: BrushDynamics? = null
    var brushTip: BrushTipBitmap? = null
    var baseRadius: Float = 16f
    var colorArgb: Int = 0xFF1E1E20.toInt()
    var opacity: Float = 0.95f
    var seed: Long = 1L
    var simSpeedMin: Float = 0f
    var simSpeedRange: Float = 0f

    var firstSx: Float = 0f
    var firstSy: Float = 0f
    var firstTMs: Double = 0.0
    var firstPressure: Float = -1f
    var firstTouchMajor: Float = -1f
    var firstTilt: Float = 0f
    var firstOrientation: Float = 0f

    val viewScreenToCanvas = FloatArray(9)
    val samples = RawSampleBuffer(64)
    val predicted = RawSampleBuffer(16)

    var hasProvenanceMeta: Boolean = false
    var provenanceInputFlags: Int = 0
    var provenancePauseMs: Long = 0L
    var provenanceDurationMs: Long = 0L

    fun reset() {
        isBegin = false
        isEnd = false
        isCancel = false
        constrainCmd = -1
        processed = false
        hasPredictionUpdate = false
        brushOverrides = null
        brushDynamics = null
        brushTip = null
        simSpeedMin = 0f
        simSpeedRange = 0f
        hasProvenanceMeta = false
        provenanceInputFlags = 0
        provenancePauseMs = 0L
        provenanceDurationMs = 0L
        samples.clear()
        predicted.clear()
    }
}

/**
 * Pont entre les gestes de l'arbitre (mode sélection ou transformation) et l'état de la sélection côté appli.
 * Tous les appels arrivent sur le thread UI, en coordonnées de toile.
 */
interface SelectionTouchHost {
    fun lassoBegin(cx: Float, cy: Float)
    fun lassoMove(cx: Float, cy: Float)

    /** Lever du doigt : le contour se ferme et part au moteur s'il est assez grand. */
    fun lassoEnd()
    fun lassoCancel()

    /** Renvoie true si le doigt touche le cadre ou une poignée ; [zoom] = pixels d'écran par pixel de toile. */
    fun transformDown(cx: Float, cy: Float, zoom: Float): Boolean
    fun transformDrag(cx: Float, cy: Float)
    fun transformDragEnd()

    /** Appui long sur une poignée d'angle : mise à l'échelle libre. */
    fun transformFreeScale()
    fun transformPinch(
        prevMidX: Float,
        prevMidY: Float,
        midX: Float,
        midY: Float,
        scaleFactor: Float,
        deltaAngleRad: Float,
    )

    /** Tape à 2 ou 3 doigts : équivalent du bouton Annuler. */
    fun transformCancelRequested()
}

private const val SELECTION_VEIL_ALPHA = 0.18f

/**
 * Surface de dessin basse latence basée sur [SurfaceView] et [GLFrontBufferedRenderer].
 * Tous les appels au moteur C++ sont exécutés sur le thread GL du [GLRenderer].
 */
class EsquisseCanvasView(
    context: Context,
    private val documentDir: String,
    requestedCanvasWidth: Int = 0,
    requestedCanvasHeight: Int = 0,
    initialTransform: ViewTransform,
    hasRestoredTransform: Boolean,
    private val restoredViewWidth: Int = 0,
    private val restoredViewHeight: Int = 0,
    private val onHistoryChanged: (canUndo: Boolean, canRedo: Boolean) -> Unit,
    private val onHistoryActionConfirmed: (isUndo: Boolean) -> Unit,
    private val onTransformChanged: (ViewTransform) -> Unit,
    private val onViewReset: () -> Unit = {},
    private val onStrokeDrawingChanged: (Boolean) -> Unit = {},
    private val onGestureEvent: (GestureEvent) -> Unit = {},
    private val onFirstFrameRendered: () -> Unit = {},
) : SurfaceView(context), GLFrontBufferedRenderer.Callback<StrokeRenderBatch> {

    var brushType: Int = EsquisseConstants.BRUSH_PENCIL
    var brushOverrides: BrushOverrides? = null
    var brushDynamics: BrushDynamics? = null

    /** Pointe bitmap de la brosse active, enregistrée dans le moteur au premier trait qui s'en sert. */
    var brushTip: BrushTipBitmap? = null

    /** Non nul avec le tampon de clonage : l'appui long pose la source au lieu de prélever une couleur. */
    var cloneSource: CloneSourceMode? by mutableStateOf(null)
    var onCloneSourceSet: (rc: Int) -> Unit = {}

    /** Point de la dernière source acceptée par le moteur, pour son repère. */
    var cloneSourcePoint: Pair<Float, Float>? by mutableStateOf(null)
        private set

    /** Dernier réglage accepté (thread GL). */
    private var cloneMode = CloneSourceMode(CloneSourceMode.ACTIVE_LAYER, aligned = true)

    /** Pointes déjà données au moteur ; un identifiant libéré peut resservir pour une autre pointe. */
    private val registeredTips = HashMap<Int, BrushTipBitmap>()

    /** Aimantation à la grille, renvoyée au moteur après chaque initialisation. */
    @Volatile
    var gridSnap: GridSnap = GridSnap()
        private set

    fun applyGridSnap(snap: GridSnap) {
        if (snap == gridSnap) return
        gridSnap = snap
        runOnEngine { it.setGridSnap(gridSnap) }
    }

    /** Change le calque ou le mode aligné (null : inchangé) sans reposer la source ; sans source posée, ne fait rien. */
    fun reapplyCloneSource(layerId: Int? = null, aligned: Boolean? = null, onResult: (rc: Int) -> Unit = {}) {
        runOnEngine { e ->
            val (x, y) = cloneSourcePoint ?: return@runOnEngine
            val rc = setCloneSource(e, x, y, CloneSourceMode(layerId ?: cloneMode.layerId, aligned ?: cloneMode.aligned))
            post { onResult(rc) }
        }
    }

    private fun setCloneSource(e: EsquisseEngine, x: Float, y: Float, mode: CloneSourceMode): Int {
        val rc = e.cloneSetSource(x, y, mode.layerId, mode.aligned)
        if (rc >= 0) {
            cloneSourcePoint = x to y
            cloneMode = mode
        }
        return rc
    }

    /** Pose ou déplace la source ; le mode aligné repart de ce point. */
    fun placeCloneSource(x: Float, y: Float, mode: CloneSourceMode) {
        runOnEngine { e ->
            val rc = setCloneSource(e, x, y, mode)
            post { onCloneSourceSet(rc) }
        }
    }

    fun clearCloneSource() {
        runOnEngine { e ->
            cloneSourcePoint = null
            e.cloneClearSource()
        }
    }
    var eraserBrushType: Int = EsquisseConstants.BRUSH_ERASER
    var brushRadiusPx: Float = 16f
    var brushOpacity: Float = 0.95f
    var brushColorArgb: Int = 0xFF1E1E20.toInt()

    // ---- Atelier (U2) : miroir de vue, pipette, réglages du moteur, travail de fond ----

    /** Miroir horizontal de la vue : appliqué à la matrice de rendu et aux coordonnées tactiles, jamais au document. */
    @Volatile
    var mirror: Boolean = false
        set(value) {
            field = value
            requestMulti("L150")
        }

    // ---- Sélection et transformation : l'arbitre aiguille les doigts, l'état vit dans [SelectionTouchHost] ----

    /** Ce que fait un doigt posé : tracer, entourer une zone, transformer. Fixé par l'interface (thread UI). */
    var interactionMode: InteractionMode
        get() = arbiter.interaction
        set(value) {
            arbiter.interaction = value
        }

    var selectionHost: SelectionTouchHost? = null
    private var transformDragging = false

    /** Le moteur a gagné une étape d'historique hors trait (sélection effacée, copiée, transformation validée). */
    fun notifyHistoryExtended() {
        canUndoState = true
        canRedoState = false
        post { onHistoryChanged(canUndoState, canRedoState) }
    }

    /** Réglages poussés au moteur après chaque (ré)initialisation du rendu ; exécuté sur le thread GL. */
    @Volatile
    var engineSetup: ((EsquisseEngine) -> Unit)? = null

    /** Pipette : état lu par l'interface (le pavé est réécrit sur le thread GL, une lecture déchirée est sans gravité). */
    val pickerPatch = IntArray(PICKER_PATCH * PICKER_PATCH)
    @Volatile
    var pickerColor: Int = 0
    var onPickerChanged: (active: Boolean, screenX: Float, screenY: Float) -> Unit = { _, _, _ -> }
    /** Le doigt est resté posé ~450 ms après un tracé : le moteur redresse la forme (vibration légère). */
    var onShapeHeld: () -> Unit = {}
    var onColorPicked: (argb: Int?, rc: Int) -> Unit = { _, _ -> }

    /** Outil de remplissage : un tap (sans glissement) appelle [onFillTap] avec le point de toile, aucun trait n'est tracé. */
    @Volatile
    var fillTool: Boolean = false
    var onFillTap: (cx: Float, cy: Float) -> Unit = { _, _ -> }
    private var fillPending = false
    private var fillCanvasX = 0f
    private var fillCanvasY = 0f
    private var fillDownRawX = 0f
    private var fillDownRawY = 0f
    private var lastRawX = 0f
    private var lastRawY = 0f

    /**
     * Calque actif verrouillé (retour d'essai : « verrouillage par calque ») : lu au début de chaque trait ; un trait
     * refusé n'atteint pas le moteur et [onDrawBlocked] prévient l'écran.
     */
    @Volatile var drawBlocked: Boolean = false
    var onDrawBlocked: () -> Unit = {}

    /** Trait refusé par le moteur au départ (estompe ou tampon sur un calque vectoriel) : rien n'est dessiné. */
    var onStrokeRefused: () -> Unit = {}

    /** La gomme vectorielle a laissé des traits entiers : coupe trop lourde. */
    var onVectorEraserIncomplete: () -> Unit = {}
    private var blockedStroke = false

    /** Dernier point touché, en pixels de la vue (pour situer les retours visuels, ex. QuickShape validé). */
    val lastTouchX: Float get() = lastRawX
    val lastTouchY: Float get() = lastRawY

    private val pickerBytes = ByteArray(PICKER_PATCH * PICKER_PATCH * 4)
    private val pickerReadQueued = java.util.concurrent.atomic.AtomicBoolean(false)
    @Volatile private var pickerX = 0f
    @Volatile var pickerLayerOnly = false
    @Volatile private var pickerY = 0f
    private val longPressRunnable = Runnable { arbiter.onLongPressTimeout(System.nanoTime() / 1_000_000.0) }

    /** Exécute [block] sur le thread de rendu, document ouvert et rendu prêt. */
    fun runOnEngine(redraw: Boolean = false, block: (EsquisseEngine) -> Unit) {
        if (destroyed) return
        frontBufferedRenderer.execute {
            ensureDocumentAndGlOnGlThread()
            if (docOpened && glInitialized) {
                block(engine)
                if (redraw) refreshHistoryState(onlyIfChanged = true)
            }
        }
        if (redraw) requestMulti("L191")
    }

    val canvasWidthPx: Int get() = engine.canvasWidth
    val canvasHeightPx: Int get() = engine.canvasHeight

    val currentTransform: ViewTransform get() = activeTransform

    var stylusOnly: Boolean
        get() = arbiter.stylusOnly
        set(value) {
            arbiter.stylusOnly = value
        }

    var allowUndoRedoGestures: Boolean
        get() = arbiter.allowUndoRedoGestures
        set(value) {
            arbiter.allowUndoRedoGestures = value
        }

    var allowQuickPinchReset: Boolean
        get() = arbiter.allowQuickPinchReset
        set(value) {
            arbiter.allowQuickPinchReset = value
        }

    /** Courbe de pression du stylet (réglage global) ; lue sur le thread UI à chaque événement tactile. */
    @Volatile
    var pressureCurve: PressureCurve = PressureCurve.LINEAR

    /** Profils de geste : la plage de vitesse calibrée de l'outil part avec le lot de début de trait. */
    var gestureProfiles: GestureProfiles? = null

    var palmThresholdMm: Float = GestureArbiter.DEFAULT_PALM_THRESHOLD_MM
        set(value) {
            field = value
            arbiter.palmTouchMajorPx = GestureArbiter.mmToPx(value, resources.displayMetrics.xdpi)
        }

    private val budget = MemoryBudget.measureAndCalculate(
        context = context,
        screenWidthPx = context.resources.displayMetrics.widthPixels.coerceAtLeast(1920),
        screenHeightPx = context.resources.displayMetrics.heightPixels.coerceAtLeast(1200),
    )

    internal val animationPreviewCacheBytes: Int
        get() = (budget.engineBudgetBytes / 16).coerceIn(1024L * 1024, 12L * 1024 * 1024).toInt()
    private val resolvedCanvasSize = if (requestedCanvasWidth > 0 && requestedCanvasHeight > 0) {
        MemoryBudget.clampDimensionsToBudget(requestedCanvasWidth, requestedCanvasHeight, budget)
    } else {
        budget.canvasWidth to budget.canvasHeight
    }
    private val dpPerPx: Float = context.resources.displayMetrics.density.coerceAtLeast(1f)
    private val createdAtNs = System.nanoTime()
    private var firstFrameLogged = false

    private val engine = EsquisseEngine(
        budgetBytes = budget.engineBudgetBytes,
        canvasWidth = resolvedCanvasSize.first,
        canvasHeight = resolvedCanvasSize.second,
        dpPerPx = dpPerPx,
    ).also { it.setCopySuffix(context.getString(R.string.copy_suffix)) }

    private val batchPool = ConcurrentLinkedQueue<StrokeRenderBatch>().apply {
        repeat(16) { add(StrokeRenderBatch()) }
    }
    private val pointerCoords = FloatArray(4)

    /** Tampon des échantillons de tracé rééchantillonnés au rythme de l'affichage (thread UI uniquement). */
    private val resampler = DisplayResampler()

    // Interrupteurs de diagnostic : variante « mesure » seulement, lus à l'ouverture de la feuille dans
    // <fichiers externes>/diag.txt (lignes « reechant=0 », « prediction=0 », « voile=0 »).
    private val diagFile: Map<String, String> = readDiagFile(context)
    private val diagSwitches: Map<String, Boolean> =
        diagFile.filterKeys { it != DIAG_PROFILE_KEY }.mapValues { it.value != "0" }
    /** Classe d'appareil forcée par « profil=modeste|standard|puissant » (variante « mesure » seulement). */
    private val forcedDeviceClass: DeviceClass? =
        if (BuildConfig.DIAGNOSTIC_LOGS) DeviceClass.fromId(diagFile[DIAG_PROFILE_KEY]) else null
    /** Tranche de travail de fond (µs) : celle du profil d'appareil, fixée avant glInit. */
    @Volatile
    private var idleSliceUs = DeviceClassifier.profileFor(DeviceClass.MODEST).idleSliceUs
    /** Régulateur du travail de fond (évolution 17, phase 2) : thread UI. */
    private var idleGovernor = IdleGovernor(idleSliceUs)
    /** Budget de la prochaine tranche de travail de fond (µs), choisi par le régulateur sur le thread UI. */
    @Volatile
    private var nextIdleBudgetUs = idleSliceUs
    /** Coût de la dernière image front (drain + rendu, ms), mesuré sur le thread GL. */
    @Volatile
    private var lastFrontCostMs = 0.0
    private var idleFramePosted = false
    private var lastLoggedMisses = 0
    private val useResampling = diagSwitches["reechant"] ?: USE_DISPLAY_RESAMPLING
    private val useTipPrediction = diagSwitches["prediction"] ?: USE_TIP_PREDICTION
    /** Voile de rafraîchissement pendant le tracé (voir DrawingRefresh). */
    val useDrawingRefresh = diagSwitches["voile"] ?: true
    private val diagFrontDraws = java.util.concurrent.atomic.AtomicInteger(0)
    private var diagLastMs = 0.0
    private val usePredictionV1 = BuildConfig.DIAGNOSTIC_LOGS && diagSwitches["prediction_v1"] == true
    private val tipPredictor = TipPredictor(
        dpPerPx = dpPerPx,
        legacyMode = usePredictionV1,
    )
    private var highRefreshActive = false
    private val moveScratch = RawSampleBuffer(64)
    private val upScratch = RawSampleBuffer(16)
    private var lastPredictPushMs = Double.NEGATIVE_INFINITY
    private var uiHadPredicted = false

    /**
     * Commandes de trait (début, points, fin, annulation) déposées par le thread UI et vidées EN ENTIER à
     * chaque image sur le thread GL. Une seule demande de rendu front est en attente à la fois : sinon
     * GLFrontBufferedRenderer rend une image par événement tactile, et la file grossit
     * pendant tout le trait (mesuré sur SM-T510 : jusqu'à 750 ms de retard sous le doigt).
     */
    private val commandQueue = ConcurrentLinkedQueue<StrokeRenderBatch>()
    private val frontRequested = java.util.concurrent.atomic.AtomicBoolean(false)

    /** Instant (System.nanoTime) de la dernière demande d'image front : détecte un drapeau resté bloqué. */
    @Volatile private var frontRequestNs = 0L
    private val frameToken = StrokeRenderBatch()
    private val glPredicted = RawSampleBuffer(16)
    private var glLastSampleT = -1.0
    private var glStrokeDownT = -1.0
    private var glStartFrames = 0
    private var glFirstTipPending = false
    private val glTip = if (BuildConfig.DIAGNOSTIC_LOGS) FloatArray(2) else null
    private var glStartSamples = 0

    // Matrices pré-allouées sur le thread GL uniquement
    private val glBaseViewMatrix = FloatArray(9)
    private val glBufferMatrix = FloatArray(9)
    private val glEffectiveMatrix = FloatArray(9)
    private val glFlippedMatrix = FloatArray(9)

    // État touché uniquement sur le thread GL
    private var docOpened = false
    private var glInitialized = false
    private var destroyed = false
    private var sessionOpened = false
    private var sessionOpenMonoMs = 0L

    @Volatile
    private var activeTransform: ViewTransform = initialTransform
    private var hasUserTransform = hasRestoredTransform
    private var restoredBoundsPending = hasRestoredTransform
    private var nextSeed = System.nanoTime()

    private var canUndoState = true
    private var canRedoState = false

    private val motionPredictor: MotionEventPredictor? =
        if (USE_MOTION_PREDICTION) MotionEventPredictor.newInstance(this) else null

    private val glRenderer = GLRenderer(eglSpecFactory = { Gles3EglSpec }).apply {
        start("EsquisseGL")
    }

    private val eglContextCallback = object : GLRenderer.EGLContextCallback {
        override fun onEGLContextCreated(eglManager: EGLManager) {
            ensureDocumentAndGlOnGlThread()
        }

        override fun onEGLContextDestroyed(eglManager: EGLManager) {
            glInitialized = false
        }
    }

    private val frontBufferedRenderer: GLFrontBufferedRenderer<StrokeRenderBatch>

    private val arbiter: GestureArbiter = GestureArbiter(
        initialTransform = initialTransform,
        usePalmContactGrowth = BuildConfig.DIAGNOSTIC_LOGS && diagSwitches["paume_contact"] == true,
        palmTouchMajorPx = GestureArbiter.mmToPx(
            GestureArbiter.DEFAULT_PALM_THRESHOLD_MM,
            context.resources.displayMetrics.xdpi,
        ),
        listener = object : GestureArbiter.Listener {
            override fun onStrokeBegin(
                sx: Float,
                sy: Float,
                tMs: Double,
                pressure: Float,
                touchMajor: Float,
                tilt: Float,
                orientation: Float,
                isEraser: Boolean,
            ) {
                cancelIdleCommit()
                idleHandler.removeCallbacks(longPressRunnable)
                idleHandler.postDelayed(longPressRunnable, GestureArbiter.DEFAULT_LONG_PRESS_MS.toLong())
                if (drawBlocked) {
                    blockedStroke = true
                    setDrawingFrameRate(false)
                    post { onDrawBlocked() }
                    return
                }
                if (fillTool && !isEraser) {
                    val c = activeTransform.screenToCanvas(sx, sy)
                    fillCanvasX = c.x
                    fillCanvasY = c.y
                    fillDownRawX = lastRawX
                    fillDownRawY = lastRawY
                    fillPending = true
                    setDrawingFrameRate(false)
                    return
                }
                activeStrokeTrack = true
                uiHadPredicted = false
                lastPredictPushMs = Double.NEGATIVE_INFINITY
                setDrawingFrameRate(true)
                lastStrokeSx = sx
                lastStrokeSy = sy
                lastStrokePressure = pressure
                lastStrokeTouchMajor = touchMajor
                lastStrokeTilt = tilt
                lastStrokeOrientation = orientation
                lastStrokeTMs = tMs
                if (useResampling) {
                    resampler.begin(sx, sy, tMs, pressure, touchMajor, tilt, orientation)
                }
                if (useResampling || useTipPrediction) {
                    tipPredictor.reset()
                    tipPredictor.add(sx, sy, tMs, pressure, touchMajor, tilt, orientation)
                }
                post { onStrokeDrawingChanged(true) }
                strokeStartMonoMs = downStrokeMonoMs
                val batch = acquireBatch()
                batch.isBegin = true
                batch.hasProvenanceMeta = true
                batch.provenanceInputFlags = downProvenanceInputFlags
                batch.provenancePauseMs = downProvenancePauseMs
                batch.brush = if (isEraser) eraserBrushType else brushType
                batch.brushOverrides = if (isEraser) null else brushOverrides
                batch.brushDynamics = if (isEraser) null else brushDynamics
                batch.brushTip = if (isEraser) null else brushTip
                batch.baseRadius = brushRadiusPx
                batch.colorArgb = brushColorArgb
                batch.opacity = brushOpacity
                batch.seed = ++nextSeed
                gestureProfiles?.let { batch.takeSimSpeed(it, activeToolIsStylus) }
                activeTransform.writeScreenToCanvasMatrix(batch.viewScreenToCanvas)
                batch.firstSx = sx
                batch.firstSy = sy
                batch.firstTMs = tMs
                batch.firstPressure = pressure
                batch.firstTouchMajor = touchMajor
                batch.firstTilt = tilt
                batch.firstOrientation = orientation
                commandQueue.add(batch)
                // Premier point affiché tout de suite ; les suivants partent au vsync.
                requestFrontFrame(force = true)
                ensureFrameCallback()
            }

            // onShapeHold() de l'arbitre ne déclenche plus le retour haptique : il part quand le moteur annonce une
            // forme reconnue (drainCommandsOnGlThread, es_stroke_shape_state).

            override fun onStrokeConstrain(constrained: Boolean) {
                // La commande passe après les échantillons déjà reçus.
                flushResampler()
                val batch = acquireBatch()
                batch.constrainCmd = if (constrained) 1 else 0
                commandQueue.add(batch)
                requestFrontFrame(force = true)
                ensureFrameCallback()
            }

            override fun onStrokeMove() {
                // Les échantillons sont extraits et envoyés juste après arbitrage dans onTouchEvent.
            }

            override fun onLassoBegin(sx: Float, sy: Float) {
                cancelIdleCommit()
                setDrawingFrameRate(true)
                val c = activeTransform.screenToCanvas(sx, sy)
                post { onStrokeDrawingChanged(true) }
                selectionHost?.lassoBegin(c.x, c.y)
            }

            override fun onLassoMove(sx: Float, sy: Float) {
                val c = activeTransform.screenToCanvas(sx, sy)
                selectionHost?.lassoMove(c.x, c.y)
            }

            override fun onLassoEnd() {
                setDrawingFrameRate(false)
                post { onStrokeDrawingChanged(false) }
                selectionHost?.lassoEnd()
            }

            override fun onLassoCancel() {
                setDrawingFrameRate(false)
                post { onStrokeDrawingChanged(false) }
                selectionHost?.lassoCancel()
            }

            override fun onTransformDown(sx: Float, sy: Float) {
                val c = activeTransform.screenToCanvas(sx, sy)
                transformDragging = selectionHost?.transformDown(c.x, c.y, activeTransform.zoom) == true
                idleHandler.removeCallbacks(longPressRunnable)
                if (transformDragging) {
                    idleHandler.postDelayed(longPressRunnable, GestureArbiter.DEFAULT_LONG_PRESS_MS.toLong())
                }
            }

            override fun onTransformDragMove(sx: Float, sy: Float) {
                if (!transformDragging) return
                val c = activeTransform.screenToCanvas(sx, sy)
                selectionHost?.transformDrag(c.x, c.y)
            }

            override fun onTransformDragEnd() {
                idleHandler.removeCallbacks(longPressRunnable)
                if (!transformDragging) return
                transformDragging = false
                selectionHost?.transformDragEnd()
            }

            override fun onTransformLongPress() {
                if (transformDragging) selectionHost?.transformFreeScale()
            }

            override fun onTransformPinch(
                prevMidX: Float,
                prevMidY: Float,
                midX: Float,
                midY: Float,
                scaleFactor: Float,
                deltaAngleRad: Float,
            ) {
                val p = activeTransform.screenToCanvas(prevMidX, prevMidY)
                val m = activeTransform.screenToCanvas(midX, midY)
                selectionHost?.transformPinch(p.x, p.y, m.x, m.y, scaleFactor, deltaAngleRad)
            }

            override fun onTransformCancelRequest() {
                selectionHost?.transformCancelRequested()
            }

            override fun onPickerBegin(sx: Float, sy: Float) = pickerAt(sx, sy)

            override fun onPickerMove(sx: Float, sy: Float) = pickerAt(sx, sy)

            override fun onPickerEnd(sx: Float, sy: Float) {
                val c = activeTransform.screenToCanvas(sx, sy)
                post { onPickerChanged(false, 0f, 0f) }
                if (c.x < 0f || c.y < 0f || c.x >= engine.canvasWidth || c.y >= engine.canvasHeight) return
                val clone = cloneSource
                if (clone != null) {
                    placeCloneSource(c.x, c.y, clone)
                    return
                }
                runOnEngine { e ->
                    val v = if (pickerLayerOnly) e.pickColorLayer(c.x, c.y, -1) else e.pickColor(c.x, c.y)
                    val argb = if (v >= 0L && ((v ushr 24) and 0xFFL) > 0L) {
                        v.toInt() or 0xFF000000.toInt()
                    } else {
                        null
                    }
                    post { onColorPicked(argb, if (v >= 0L) EsquisseConstants.ES_OK else v.toInt()) }
                }
            }

            override fun onPickerCancel() {
                post { onPickerChanged(false, 0f, 0f) }
            }

            override fun onStrokeEnd() {
                idleHandler.removeCallbacks(longPressRunnable)
                if (blockedStroke) {
                    blockedStroke = false
                    return
                }
                if (fillPending) {
                    fillPending = false
                    if (hypot(lastRawX - fillDownRawX, lastRawY - fillDownRawY) < FILL_TAP_SLOP_PX &&
                        fillCanvasX >= 0f && fillCanvasY >= 0f &&
                        fillCanvasX < engine.canvasWidth && fillCanvasY < engine.canvasHeight
                    ) {
                        post { onFillTap(fillCanvasX, fillCanvasY) }
                    }
                    return
                }
                activeStrokeTrack = false
                uiHadPredicted = false
                val nowMonoMs = SystemClock.elapsedRealtime()
                val durationMs = if (strokeStartMonoMs > 0L) (nowMonoMs - strokeStartMonoMs).coerceAtLeast(1L) else 0L
                strokeStartMonoMs = 0L
                lastStrokeEndMonoMs = nowMonoMs
                lastPredictPushMs = Double.NEGATIVE_INFINITY
                post { onStrokeDrawingChanged(false) }
                // Derniers points livrés avec ACTION_UP / ACTION_POINTER_UP actif avant la fin du trait.
                if (upScratch.count > 0) {
                    if (useResampling) {
                        resampler.push(upScratch)
                        if (useTipPrediction) tipPredictor.add(upScratch)
                    } else {
                        val upBatch = acquireBatch()
                        upBatch.samples.copyFrom(upScratch)
                        commandQueue.add(upBatch)
                    }
                    upScratch.clear()
                }
                // Tout le tampon part avant la fin du trait, dans l'ordre.
                flushResampler()
                resampler.reset()
                // Fin du trait traitée sur la couche front ; le commit (passage à la couche multi-tampons) est
                // différé à un moment calme : fait à chaque lever, il retardait de 60 à 90 ms la première image du
                // trait suivant, et le rangement des tuiles relues tombait au début de ce trait (mesuré sur SM-T510).
                val endBatch = acquireBatch()
                endBatch.isEnd = true
                endBatch.hasProvenanceMeta = durationMs > 0L
                endBatch.provenanceDurationMs = durationMs
                commandQueue.add(endBatch)
                requestFrontFrame(force = true)
                ensureFrameCallback()
                scheduleIdleWork()
                scheduleIdleCommit()
            }

            override fun onStrokeCancel() {
                idleHandler.removeCallbacks(longPressRunnable)
                if (blockedStroke) {
                    blockedStroke = false
                    return
                }
                fillPending = false
                activeStrokeTrack = false
                uiHadPredicted = false
                strokeStartMonoMs = 0L
                lastStrokeEndMonoMs = SystemClock.elapsedRealtime()
                lastPredictPushMs = Double.NEGATIVE_INFINITY
                upScratch.clear()
                resampler.reset()
                post { onStrokeDrawingChanged(false) }
                frontBufferedRenderer.cancel()
                frontRequested.set(false)
                setDrawingFrameRate(false)
                commandQueue.add(acquireBatch().apply { isCancel = true })
                requestMulti("L432")
            }

            override fun onTransformChanged(transform: ViewTransform) {
                activeTransform = transform
                hasUserTransform = true
                // Rappel du constructeur (et non cette méthode elle-même : récursion infinie au premier zoom).
                this@EsquisseCanvasView.onTransformChanged(transform)
                requestMulti("L440")
            }

            override fun onUndo() {
                undo()
            }

            override fun onRedo() {
                redo()
            }

            override fun onResetView() {
                resetView()
                post { onViewReset() }
            }
        },
    ).apply {
        gestureEventObserver = { event ->
            post { onGestureEvent(event) }
        }
    }

    private val surfaceSizeCallback = object : SurfaceHolder.Callback {
        override fun surfaceCreated(holder: SurfaceHolder) = Unit

        override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
            if (restoredBoundsPending && width > 0 && height > 0) {
                // Vue restaurée : on l'adapte à l'écran réel (taille/orientation changées) une seule fois.
                restoredBoundsPending = false
                val bounded = ViewRestore.fitToView(
                    t = activeTransform,
                    canvasWidth = engine.canvasWidth,
                    canvasHeight = engine.canvasHeight,
                    viewWidth = width,
                    viewHeight = height,
                    savedViewWidth = restoredViewWidth,
                    savedViewHeight = restoredViewHeight,
                )
                if (bounded != activeTransform) {
                    activeTransform = bounded
                    arbiter.transform = bounded
                    post { onTransformChanged(bounded) }
                }
            } else if (!hasUserTransform && width > 0 && height > 0) {
                val fitted = ViewTransform.fitToScreen(
                    canvasWidth = engine.canvasWidth,
                    canvasHeight = engine.canvasHeight,
                    viewWidth = width,
                    viewHeight = height,
                )
                activeTransform = fitted
                arbiter.transform = fitted
                hasUserTransform = true
                post { onTransformChanged(fitted) }
            }
            requestMulti("L495")
        }

        override fun surfaceDestroyed(holder: SurfaceHolder) {
            highRefreshActive = false
        }
    }

    private fun setDrawingFrameRate(active: Boolean) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S || highRefreshActive == active) return
        val surface = holder.surface ?: return
        if (!surface.isValid) return
        if (active) {
            val maxHz = display?.supportedModes?.maxOfOrNull { it.refreshRate } ?: display?.refreshRate ?: 60f
            if (maxHz <= 61f) return
            runCatching {
                surface.setFrameRate(
                    maxHz,
                    Surface.FRAME_RATE_COMPATIBILITY_DEFAULT,
                    Surface.CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS,
                )
            }
            highRefreshActive = true
        } else {
            runCatching {
                surface.setFrameRate(
                    0f,
                    Surface.FRAME_RATE_COMPATIBILITY_DEFAULT,
                    Surface.CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS,
                )
            }
            highRefreshActive = false
        }
    }

    init {
        logOpen("vue créée, moteur créé")
        glRenderer.registerEGLContextCallback(eglContextCallback)
        holder.addCallback(surfaceSizeCallback)
        frontBufferedRenderer = GLFrontBufferedRenderer(this, this, glRenderer)
    }

    /** Lit le pavé 21 x 21 sous le doigt (en coordonnées de l'arbitre) ; une seule lecture en attente à la fois. */
    private fun pickerAt(sx: Float, sy: Float) {
        pickerX = sx
        pickerY = sy
        val realX = if (mirror) width - sx else sx
        post { onPickerChanged(true, realX, sy) }
        if (!pickerReadQueued.compareAndSet(false, true)) return
        runOnEngine { e ->
            pickerReadQueued.set(false)
            val c = activeTransform.screenToCanvas(pickerX, pickerY)
            val half = PICKER_PATCH / 2
            val rc = e.readCompositePatch(
                Math.floor(c.x.toDouble()).toInt() - half, Math.floor(c.y.toDouble()).toInt() - half,
                PICKER_PATCH, PICKER_PATCH, pickerBytes,
            )
            if (rc == EsquisseConstants.ES_OK) {
                for (i in pickerPatch.indices) {
                    val o = i * 4
                    pickerPatch[i] = 0xFF000000.toInt() or ((pickerBytes[o].toInt() and 0xFF) shl 16) or
                        ((pickerBytes[o + 1].toInt() and 0xFF) shl 8) or (pickerBytes[o + 2].toInt() and 0xFF)
                }
                pickerColor = pickerPatch[pickerPatch.size / 2]
            }
            post { onPickerChanged(true, if (mirror) width - pickerX else pickerX, pickerY) }
        }
    }

    private fun acquireBatch(): StrokeRenderBatch =
        (batchPool.poll() ?: StrokeRenderBatch()).apply { reset() }

    private fun recycleBatch(batch: StrokeRenderBatch) {
        batch.reset()
        if (batchPool.size < 32) {
            batchPool.offer(batch)
        }
    }

    /** Aligne les boutons Annuler / Rétablir sur l'historique réel du moteur ; thread GL uniquement. */
    private fun refreshHistoryState(onlyIfChanged: Boolean = false) {
        val state = engine.historyState()
        if (state < 0) return
        val u = state and EsquisseConstants.HISTORY_CAN_UNDO != 0
        val r = state and EsquisseConstants.HISTORY_CAN_REDO != 0
        if (onlyIfChanged && u == canUndoState && r == canRedoState) return
        canUndoState = u
        canRedoState = r
        post { onHistoryChanged(u, r) }
    }

    private fun ensureDocumentAndGlOnGlThread() {
        if (destroyed || !engine.isCreated) return
        engine.bindGlThread()
        if (!docOpened) {
            val t = System.nanoTime()
            registerPersistedTips()
            if (engine.docOpen(documentDir) == EsquisseConstants.ES_OK) {
                docOpened = true
                if (!sessionOpened) {
                    sessionOpenMonoMs = SystemClock.elapsedRealtime()
                    val rc = engine.provenanceRecordSession(
                        event = EsquisseEngine.PROVENANCE_SESSION_OPEN,
                        activeSessionMs = 0L,
                        wallUtcEpochS = System.currentTimeMillis() / 1000L,
                        engineVersion = BuildConfig.VERSION_NAME,
                        platform = currentPlatformTag(),
                    )
                    sessionOpened = rc == EsquisseConstants.ES_OK
                }
            }
            logOpen("es_doc_open terminé en %.0f ms".format((System.nanoTime() - t) / 1e6))
        }
        if (docOpened && !glInitialized) {
            val t = System.nanoTime()
            applyPerfProfile()
            if (engine.glInit() == EsquisseConstants.ES_OK) {
                glInitialized = true
                engine.setGridSnap(gridSnap)
                if (BuildConfig.DIAGNOSTIC_LOGS) engine.setExperiments(DiagExperiments.flagsFrom(diagSwitches))
                engine.selectionSetVeil(SELECTION_VEIL_ALPHA)
                engineSetup?.invoke(engine)
                // Après glInit : la reprise éventuelle de traits du journal est faite.
                refreshHistoryState()
            }
            logOpen("es_gl_init terminé en %.0f ms".format((System.nanoTime() - t) / 1e6))
        }
    }

    /**
     * Donne au moteur les pointes images enregistrées : la reprise du journal (docOpen puis glInit), la frise et le
     * retrait sélectif refont les traits avec leur pointe d'origine.
     */
    private fun registerPersistedTips() {
        val dir = File(context.filesDir, "brush-tips")
        val store = BrushTipStore(dir)
        dir.listFiles { f -> f.extension == "tip" }.orEmpty()
            .mapNotNull { it.nameWithoutExtension.toIntOrNull() }
            .forEach { id -> store.load(id)?.let(::registerTip) }
    }

    private fun registerTip(tip: BrushTipBitmap) {
        if (registeredTips[tip.id] !== tip && engine.brushTipRegister(tip.id, tip.alpha, tip.width, tip.height) >= 0) {
            registeredTips[tip.id] = tip
        }
    }

    /**
     * Applique le profil d'appareil au moteur, avant glInit (l'anneau de relecture est alloué à l'init). Si le
     * classement n'est pas fini (premier lancement), la classe modeste vaut pour cette session. Après une première
     * init, le moteur refuse (ES_ERR_STATE) : le profil reste celui de la session.
     */
    private fun applyPerfProfile() {
        val deviceClass = DeviceProfile.sessionClass(forcedDeviceClass)
        // Historique GPU (évolution 17, phase 4) : désactivé tant qu'il n'est pas validé sur tablette ; la variante
        // « mesure » l'active avec « historique_gpu=1 » dans diag.txt.
        val gpuHistory = BuildConfig.DIAGNOSTIC_LOGS && diagSwitches["historique_gpu"] == true
        val profile = DeviceClassifier.profileFor(deviceClass).let {
            if (gpuHistory) it else it.copy(gpuUndoTiles = 0)
        }
        val rc = engine.setPerfProfile(profile)
        if (rc == EsquisseConstants.ES_OK) {
            idleSliceUs = profile.idleSliceUs
            post {
                idleGovernor = IdleGovernor(profile.idleSliceUs)
                nextIdleBudgetUs = profile.idleSliceUs
            }
        }
        if (BuildConfig.DIAGNOSTIC_LOGS) {
            android.util.Log.i(
                "EsqDiag",
                "profil d'appareil ${deviceClass.id}${if (forcedDeviceClass != null) " (forcé)" else ""}" +
                    " connu=${DeviceProfile.resolvedClass()?.id} rc=$rc $profile",
            )
        }
    }

    /** Diagnostic d'ouverture : temps écoulé depuis la création de la vue, tag « EsqOpen ». */
    private fun logOpen(what: String) {
        android.util.Log.i(
            "EsqOpen",
            "+%.0f ms depuis la création de la vue : %s".format((System.nanoTime() - createdAtNs) / 1e6, what),
        )
    }

    private val idleHandler = android.os.Handler(android.os.Looper.getMainLooper())
    @Volatile private var commitRequestedNs = 0L
    private val idleCommit = Runnable {
        commitRequestedNs = System.nanoTime()
        android.os.Trace.beginSection("esq.commit")
        frontBufferedRenderer.commit()
        android.os.Trace.endSection()
        setDrawingFrameRate(false)
        scheduleEngineIdle()
    }
    private val idleWork = Runnable {
        // Nouvelle série de tranches après un trait : l'écart avec la dernière image vue n'est pas un manque.
        idleGovernor.resetFrameClock()
        postIdleFrame()
    }

    private val engineIdleQueued = java.util.concurrent.atomic.AtomicBoolean(false)

    /** Travail de fond du moteur par tranches de 4 ms, tant qu'il en reste et qu'aucun trait n'est en cours. */
    private fun scheduleEngineIdle() {
        if (destroyed || activeStrokeTrack || !engineIdleQueued.compareAndSet(false, true)) return
        frontBufferedRenderer.execute {
            engineIdleQueued.set(false)
            var more = false
            if (docOpened && glInitialized && !activeStrokeTrack && commandQueue.isEmpty()) {
                val ti = System.nanoTime()
                android.os.Trace.beginSection("esq.idle")
                more = engine.idle(nextIdleBudgetUs) == 1
                android.os.Trace.endSection()
                val idleMs = (System.nanoTime() - ti) / 1e6
                if (idleMs > 15.0) android.util.Log.i("EsqBlock", "engine.idle %.0f ms".format(idleMs))
            }
            // Tranche suivante à l'image suivante : le régulateur mesure l'écart entre images et dose le budget.
            if (more) idleHandler.post { postIdleFrame() }
        }
    }

    private val idleFrameCallback = Choreographer.FrameCallback { frameTimeNanos ->
        idleFramePosted = false
        if (destroyed || activeStrokeTrack) return@FrameCallback
        val nominal = nominalFrameMs()
        idleGovernor.onFrame(frameTimeNanos / 1_000_000.0, nominal)
        nextIdleBudgetUs = idleGovernor.budgetUs(nominal, lastFrontCostMs)
        if (BuildConfig.DIAGNOSTIC_LOGS && idleGovernor.missedFrames != lastLoggedMisses) {
            lastLoggedMisses = idleGovernor.missedFrames
            android.util.Log.i(
                "EsqDiag",
                "régulateur : image manquée (%d), facteur %.3f, tranche %d µs".format(
                    lastLoggedMisses, idleGovernor.factor, nextIdleBudgetUs,
                ),
            )
        }
        scheduleEngineIdle()
    }

    private fun postIdleFrame() {
        if (destroyed || activeStrokeTrack || idleFramePosted) return
        idleFramePosted = true
        choreographer.postFrameCallback(idleFrameCallback)
    }

    private fun nominalFrameMs(): Double {
        val rate = display?.refreshRate ?: 60f
        return 1000.0 / (if (rate > 1f) rate.toDouble() else 60.0)
    }

    private fun scheduleIdleWork() {
        idleHandler.removeCallbacks(idleWork)
        idleHandler.postDelayed(idleWork, IDLE_WORK_DELAY_MS)
    }

    private fun scheduleIdleCommit() {
        idleHandler.removeCallbacks(idleCommit)
        idleHandler.postDelayed(idleCommit, IDLE_COMMIT_DELAY_MS)
    }

    private fun cancelIdleCommit() {
        idleHandler.removeCallbacks(idleWork)
        idleHandler.removeCallbacks(idleCommit)
    }

    /**
     * Une image front par rafraîchissement de l'écran : les événements remplissent la file, ce rappel (thread UI,
     * au vsync) demande l'image qui les ajoute tous. Il se re-poste tant qu'un trait est actif ou que la file
     * n'est pas vide, puis s'arrête (aucun travail à vide).
     */
    private val frameCallback = object : Choreographer.FrameCallback {
        override fun doFrame(frameTimeNanos: Long) {
            if (destroyed) {
                frameCallbackPosted = false
                return
            }
            if (activeStrokeTrack || !commandQueue.isEmpty()) {
                if (activeStrokeTrack && !fillPending && !arbiter.isPicking) {
                    // Doigt posé sans nouvel événement (Android n'envoie plus d'ACTION_MOVE quand il est immobile) :
                    // le battement relance le dernier point brut pour le rattrapage et pour le délai QuickShape.
                    val nowMs = max(lastStrokeTMs, frameTimeNanos / 1_000_000.0)
                    if (useResampling) {
                        // Échantillons réels (et synthétique) dus à cette image ; sinon, doigt immobile : le
                        // battement répète le dernier point par le même tampon (jamais en double).
                        val frameMs = frameTimeNanos / 1_000_000.0
                        val batch = acquireBatch()
                        resampler.drain(frameMs, batch.samples)
                        if (batch.samples.count == 0) resampler.holdSample(frameMs, batch.samples)
                        // Pas de prédiction doigt posé en mode « forme tenue » ou hors tracé : le moteur filtre aussi.
                        var clearStalePrediction = false
                        if (useTipPrediction) {
                            tipPredictor.predict(frameMs, resampler.lastSentMs, batch.predicted, nominalFrameMs())
                            batch.hasPredictionUpdate = true
                            clearStalePrediction = uiHadPredicted && batch.predicted.count == 0
                            uiHadPredicted = batch.predicted.count > 0
                        }
                        if (batch.samples.count > 0 || batch.predicted.count > 0 || clearStalePrediction) {
                            commandQueue.add(batch)
                        } else {
                            recycleBatch(batch)
                        }
                        if (nowMs - lastStrokeTMs >= HOLD_TICK_MIN_GAP_MS) arbiter.onHoldTick(nowMs)
                        if (BuildConfig.DIAGNOSTIC_LOGS && frameMs - diagLastMs >= 250.0) {
                            diagLastMs = frameMs
                            android.util.Log.i(
                                "EsqDiag",
                                "attente=%d recus=%d rejetes=%d reels=%d synth=%d maintien=%d d=%.1f age=%.1f front=%d"
                                    .format(
                                        resampler.pendingCount, resampler.diagPushed, resampler.diagRejected,
                                        resampler.diagReal, resampler.diagSynth, resampler.diagHold,
                                        resampler.delayMs, frameMs - lastStrokeTMs, diagFrontDraws.get(),
                                    ),
                            )
                        }
                    } else {
                        val frameMs = frameTimeNanos / 1_000_000.0
                        val periodMs = nominalFrameMs()
                        var tick: StrokeRenderBatch? = null
                        if (nowMs - lastStrokeTMs >= HOLD_TICK_MIN_GAP_MS) {
                            arbiter.onHoldTick(nowMs)
                            tick = acquireBatch()
                            tick.samples.add(
                                lastStrokeSx, lastStrokeSy, nowMs,
                                lastStrokePressure, lastStrokeTouchMajor, lastStrokeTilt, lastStrokeOrientation,
                            )
                        }
                        if (useTipPrediction) {
                            // Ne pas redécouper un intervalle déjà servi par ACTION_MOVE il y a moins de 0,45 période
                            // (hors prediction_v1=1, qui isole TipPredictor v1 sur le pont d'aperçu actuel).
                            if (usePredictionV1 || tick != null || frameMs - lastPredictPushMs >= periodMs * 0.45) {
                                val b = tick ?: acquireBatch()
                                val predMs = max(frameMs, lastPredictPushMs)
                                tipPredictor.predict(predMs, lastStrokeTMs, b.predicted, periodMs)
                                lastPredictPushMs = predMs
                                b.hasPredictionUpdate = true
                                val clearStale = uiHadPredicted && b.predicted.count == 0
                                uiHadPredicted = b.predicted.count > 0
                                if (tick != null || b.predicted.count > 0 || clearStale) tick = b else recycleBatch(b)
                            }
                        }
                        if (tick != null) commandQueue.add(tick)
                    }
                }
                if (!commandQueue.isEmpty()) requestFrontFrame()
                choreographer.postFrameCallback(this)
            } else {
                frameCallbackPosted = false
            }
        }
    }
    private val choreographer: Choreographer = Choreographer.getInstance()
    private var frameCallbackPosted = false

    /** Envoie tout le tampon de rééchantillonnage au moteur tout de suite, sans échantillon synthétique. */
    private fun flushResampler() {
        if (!useResampling || resampler.pendingCount == 0) return
        val batch = acquireBatch()
        resampler.flush(batch.samples)
        if (batch.samples.count > 0) commandQueue.add(batch) else recycleBatch(batch)
    }

    private fun ensureFrameCallback() {
        if (!frameCallbackPosted) {
            frameCallbackPosted = true
            choreographer.postFrameCallback(frameCallback)
        }
    }

    private fun stopFrameCallback() {
        choreographer.removeFrameCallback(frameCallback)
        frameCallbackPosted = false
    }

    /** force = début de trait : on demande toujours une image, quel que soit l'état du drapeau. */
    /**
     * Une seule image multi-tampon en attente à la fois. Mesuré sur SM-T510 : chaque événement de zoom/déplacement
     * demandait un rendu complet, la tablette n'en produit qu'un toutes les ~24 ms ; la file s'allongeait et le trait
     * suivant attendait qu'elle se vide (300 à 1 200 ms). Le rendu lit la vue au moment où il s'exécute : regrouper les
     * demandes ne perd rien, et une demande arrivée pendant un rendu en relance un seul derrière.
     */
    private val multiPending = java.util.concurrent.atomic.AtomicBoolean(false)
    @Volatile private var multiDirty = false
    @Volatile private var multiRequestNs = 0L

    private fun requestMulti(site: String) {
        val now = System.nanoTime()
        if (multiPending.compareAndSet(false, true) || now - multiRequestNs > MULTI_REQUEST_STALE_NS) {
            multiPending.set(true)
            multiDirty = false
            multiRequestNs = now
            traceSection("esq.reqMulti") { "esq.reqMulti " + site }
            frontBufferedRenderer.renderMultiBufferedLayer(mutableListOf())
            android.os.Trace.endSection()
        } else {
            multiDirty = true
        }
    }

    /** Fin d'un rendu multi-tampon (thread GL) : libère la place et relance si une demande a été regroupée. */
    private fun onMultiRendered() {
        multiPending.set(false)
        if (multiDirty) {
            multiDirty = false
            post { requestMulti("relance") }
        }
    }

    private fun requestFrontFrame(force: Boolean = false) {
        if (force) {
            frontRequested.set(true)
            frontRequestNs = System.nanoTime()
            traceSection("esq.reqFront.force") { "esq.reqFront.force q=" + commandQueue.size }
            frontBufferedRenderer.renderFrontBufferedLayer(frameToken)
            android.os.Trace.endSection()
        } else {
            // Un drapeau resté levé plus de ~2,1 périodes sans rappel (image abandonnée) ne bloque plus les suivantes.
            val now = System.nanoTime()
            val staleNs = max(20_000_000L, (nominalFrameMs() * 2.1 * 1_000_000.0).toLong())
            if (frontRequested.compareAndSet(false, true) || now - frontRequestNs > staleNs) {
                frontRequestNs = now
                traceSection("esq.reqFront") { "esq.reqFront q=" + commandQueue.size }
                frontBufferedRenderer.renderFrontBufferedLayer(frameToken)
                android.os.Trace.endSection()
            }
        }
    }

    private fun beginStrokeOnEngine(batch: StrokeRenderBatch) {
        if (batch.hasProvenanceMeta) {
            engine.provenanceSetStrokeInputMeta(
                inputSourceFlags = batch.provenanceInputFlags,
                monoDurationMs = 0L,
                interStrokePauseMs = batch.provenancePauseMs,
            )
        }
        val overrides = batch.brushOverrides
        val dynamics = batch.brushDynamics
        val rc = batch.beginWithSimSpeed(engine::setSimSpeed) {
            if (dynamics != null) {
                batch.brushTip?.let(::registerTip)
                engine.strokeBeginDynamics(
                    brush = batch.brush,
                    baseRadius = batch.baseRadius,
                    colorArgb = batch.colorArgb,
                    opacity = batch.opacity,
                    seed = batch.seed,
                    viewScreenToCanvas = batch.viewScreenToCanvas,
                    sx = batch.firstSx,
                    sy = batch.firstSy,
                    tMs = batch.firstTMs,
                    pressure = batch.firstPressure,
                    touchMajor = batch.firstTouchMajor,
                    tilt = batch.firstTilt,
                    orientation = batch.firstOrientation,
                    overrides = overrides,
                    dynamics = dynamics,
                )
            } else if (overrides != null) {
                engine.strokeBeginCustom(
                    brush = batch.brush,
                    baseRadius = batch.baseRadius,
                    colorArgb = batch.colorArgb,
                    opacity = batch.opacity,
                    seed = batch.seed,
                    viewScreenToCanvas = batch.viewScreenToCanvas,
                    sx = batch.firstSx,
                    sy = batch.firstSy,
                    tMs = batch.firstTMs,
                    pressure = batch.firstPressure,
                    touchMajor = batch.firstTouchMajor,
                    tilt = batch.firstTilt,
                    orientation = batch.firstOrientation,
                    overrides = overrides,
                )
            } else {
                engine.strokeBegin(
                    brush = batch.brush,
                    baseRadius = batch.baseRadius,
                    colorArgb = batch.colorArgb,
                    opacity = batch.opacity,
                    seed = batch.seed,
                    viewScreenToCanvas = batch.viewScreenToCanvas,
                    sx = batch.firstSx,
                    sy = batch.firstSy,
                    tMs = batch.firstTMs,
                    pressure = batch.firstPressure,
                    touchMajor = batch.firstTouchMajor,
                    tilt = batch.firstTilt,
                    orientation = batch.firstOrientation,
                )
            }
        }
        if (rc == EsquisseConstants.ES_ERR_UNSUPPORTED) post { onStrokeRefused() }
    }

    /** Vide toute la file de commandes, dans l'ordre. Renvoie true si un trait a été terminé. */
    private fun drainCommandsOnGlThread(): Boolean {
        var endedStroke = false
        val canQueryShape = docOpened && glInitialized && !commandQueue.isEmpty()
        val shapeBefore = if (canQueryShape) engine.strokeShapeState() else 0
        while (true) {
            val batch = commandQueue.poll() ?: break
            if (docOpened && glInitialized) {
                if (batch.isCancel) {
                    engine.strokeCancel()
                } else {
                    if (batch.constrainCmd >= 0) {
                        engine.strokeConstrain(batch.constrainCmd == 1)
                    }
                    if (batch.isBegin) {
                        beginStrokeOnEngine(batch)
                        glPredicted.clear()
                        glStrokeDownT = batch.firstTMs
                        glStartFrames = 0
                        glFirstTipPending = true
                        glStartSamples = 0
                    }
                    if (batch.samples.count > 0) {
                        glStartSamples += batch.samples.count
                        engine.strokeAdd(batch.samples)
                        glLastSampleT = batch.samples.timestamps[batch.samples.count - 1]
                    }
                    if (batch.hasPredictionUpdate || batch.predicted.count > 0 || batch.samples.count > 0) {
                        if (USE_MOTION_PREDICTION || useTipPrediction) {
                            glPredicted.copyFrom(batch.predicted)
                        } else {
                            glPredicted.clear()
                        }
                    }
                    if (batch.isEnd) {
                        if (batch.hasProvenanceMeta && batch.provenanceDurationMs > 0L) {
                            engine.provenanceSetStrokeInputMeta(0, batch.provenanceDurationMs, 0L)
                        }
                        if (engine.strokeEnd() == EsquisseConstants.ES_OK) {
                            endedStroke = true
                            glPredicted.clear()
                            if (engine.vectorEraserSkipped() > 0) post { onVectorEraserIncomplete() }
                        }
                    }
                }
            }
            recycleBatch(batch)
        }
        // Retour haptique seulement si le moteur a réellement reconnu une forme (transition 0 -> 1).
        if (canQueryShape && shapeBefore != 1 && engine.strokeShapeState() == 1) {
            post {
                arbiter.shapeRecognized = true
                onShapeHeld()
            }
        }
        return endedStroke
    }

    private fun computeEffectiveCanvasToScreen(transform4x4: FloatArray, bufferHeight: Int): FloatArray {
        val m = computeBufferCanvasToScreen(transform4x4)
        val h = bufferHeight.toFloat()
        // Flip = [1 0 0; 0 -1 h; 0 0 1] ; résultat = Flip × m
        glFlippedMatrix[0] = m[0]
        glFlippedMatrix[1] = m[1]
        glFlippedMatrix[2] = m[2]
        glFlippedMatrix[3] = -m[3] + h * m[6]
        glFlippedMatrix[4] = -m[4] + h * m[7]
        glFlippedMatrix[5] = -m[5] + h * m[8]
        glFlippedMatrix[6] = m[6]
        glFlippedMatrix[7] = m[7]
        glFlippedMatrix[8] = m[8]
        return glFlippedMatrix
    }

    private fun computeBufferCanvasToScreen(transform4x4: FloatArray): FloatArray {
        activeTransform.writeCanvasToScreenMatrix(glBaseViewMatrix, if (mirror) width.toFloat() else null)
        if (transform4x4.size < 16) {
            return glBaseViewMatrix
        }
        // BufferTransformer encode la rotation+translation d'écran (col-major 4x4) vers le tampon.
        glBufferMatrix[0] = transform4x4[0]
        glBufferMatrix[1] = transform4x4[4]
        glBufferMatrix[2] = transform4x4[12]
        glBufferMatrix[3] = transform4x4[1]
        glBufferMatrix[4] = transform4x4[5]
        glBufferMatrix[5] = transform4x4[13]
        glBufferMatrix[6] = 0f
        glBufferMatrix[7] = 0f
        glBufferMatrix[8] = 1f
        ViewTransform.multiply3x3(glBufferMatrix, glBaseViewMatrix, glEffectiveMatrix)
        return glEffectiveMatrix
    }

    override fun onDrawFrontBufferedLayer(
        eglManager: EGLManager,
        bufferWidth: Int,
        bufferHeight: Int,
        bufferInfo: BufferInfo,
        transform: FloatArray,
        param: StrokeRenderBatch,
    ) {
        // Les événements arrivés pendant cette image redemanderont une image.
        frontRequested.set(false)
        if (BuildConfig.DIAGNOSTIC_LOGS) diagFrontDraws.incrementAndGet()
        GLES20.glViewport(0, 0, bufferInfo.width, bufferInfo.height)
        ensureDocumentAndGlOnGlThread()
        glLastSampleT = -1.0
        traceSection("esq.drawFront") { "esq.drawFront q=" + commandQueue.size }
        InputProbe.onFrontFrame(display)
        val t0 = System.nanoTime()
        val ended = drainCommandsOnGlThread()
        if (ended) notifyStrokeEnded()
        val t1 = System.nanoTime()
        if (docOpened && glInitialized) {
            val view = computeEffectiveCanvasToScreen(transform, bufferInfo.height)
            val tip = glTip?.takeIf { android.os.Trace.isEnabled() }
            if (engine.renderFront(view, glPredicted, tip) && tip != null) {
                TipCounters.publish(tip[0], tip[1])
                if (glFirstTipPending) {
                    glFirstTipPending = false
                    TipCounters.publishFirstFrameDelay(android.os.SystemClock.uptimeMillis() - glStrokeDownT)
                }
            }
        }
        val t2 = System.nanoTime()
        lastFrontCostMs = (t2 - t0) / 1e6
        // Diagnostic du début de trait : debug et variante « mesure » seulement.
        if (BuildConfig.DIAGNOSTIC_LOGS && glStrokeDownT >= 0 && glStartFrames < 4) {
            glStartFrames++
            android.util.Log.i(
                "EsqStart",
                "image %d : +%.0f ms depuis le toucher, %d points reçus, rendu %.1f ms".format(
                    glStartFrames, android.os.SystemClock.uptimeMillis() - glStrokeDownT, glStartSamples, (t2 - t0) / 1e6,
                ),
            )
        }
        if (BuildConfig.DIAGNOSTIC_LOGS && glLastSampleT >= 0) {
            PerfProbe.record(android.os.SystemClock.uptimeMillis() - glLastSampleT, t1 - t0, t2 - t1)
        }
        android.os.Trace.endSection()
    }

    override fun onDrawMultiBufferedLayer(
        eglManager: EGLManager,
        bufferWidth: Int,
        bufferHeight: Int,
        bufferInfo: BufferInfo,
        transform: FloatArray,
        params: Collection<StrokeRenderBatch>,
    ) {
        GLES20.glViewport(0, 0, bufferInfo.width, bufferInfo.height)
        ensureDocumentAndGlOnGlThread()
        traceSection("esq.drawMulti") { "esq.drawMulti q=" + commandQueue.size }
        val td = System.nanoTime()
        val ended = drainCommandsOnGlThread()
        val drainMs = (System.nanoTime() - td) / 1e6
        if (drainMs > 15.0) android.util.Log.i("EsqBlock", "drain (multi) %.0f ms".format(drainMs))
        if (ended) notifyStrokeEnded()
        if (docOpened && glInitialized) {
            val t = System.nanoTime()
            val view = computeEffectiveCanvasToScreen(transform, bufferInfo.height)
            engine.renderFull(view)
            val fullMs = (System.nanoTime() - t) / 1e6
            if (fullMs > 15.0) android.util.Log.i("EsqBlock", "renderFull %.0f ms".format(fullMs))
            if (!firstFrameLogged) {
                firstFrameLogged = true
                logOpen("première image complète (rendu %.0f ms)".format((System.nanoTime() - t) / 1e6))
                post { onFirstFrameRendered() }
            }
        }
        // commit() peut abandonner une demande de rendu front en attente : sans cette remise à zéro, le drapeau
        // restait bloqué et plus aucune image front n'était dessinée (trait visible seulement au lever du doigt).
        frontRequested.set(false)
        onMultiRendered()
        val cr = commitRequestedNs
        if (cr != 0L) {
            commitRequestedNs = 0L
            android.util.Log.i("EsqBlock", "commit -> fin du rendu multi %.0f ms".format((System.nanoTime() - cr) / 1e6))
        }
        android.os.Trace.endSection()
    }

    private fun notifyStrokeEnded() {
        canUndoState = true
        canRedoState = false
        post { onHistoryChanged(canUndoState, canRedoState) }
    }

    /** L'écran associe les gestes rapides à des actions configurables. */
    var onQuickGesture: (QuickGesture) -> Unit = {}
    var quickGestureEnabled: (QuickGesture) -> Boolean = { false }
        set(value) {
            field = value
            updateGestureExclusion()
        }
    var quickGesturesLeftHanded: Boolean = false
        set(value) {
            field = value
            updateGestureExclusion()
        }

    private var excludedEdges: List<EdgeRect> = emptyList()

    /** Sans exclusion, le retour Android capte les glissers partis d'un bord. */
    private fun updateGestureExclusion() {
        val layers = quickGestureEnabled(QuickGesture.SWIPE_FROM_LAYERS_EDGE)
        val tools = quickGestureEnabled(QuickGesture.SWIPE_FROM_TOOLS_EDGE)
        val rects = edgeExclusionRects(
            width,
            height,
            resources.displayMetrics.density,
            left = if (quickGesturesLeftHanded) layers else tools,
            right = if (quickGesturesLeftHanded) tools else layers,
        )
        if (rects == excludedEdges) return
        excludedEdges = rects
        systemGestureExclusionRects = rects.map { android.graphics.Rect(it.left, it.top, it.right, it.bottom) }
    }

    override fun onLayout(changed: Boolean, left: Int, top: Int, right: Int, bottom: Int) {
        super.onLayout(changed, left, top, right, bottom)
        updateGestureExclusion()
    }
    private val edgeSwipe = EdgeSwipeDetector(
        dpToPx = context.resources.displayMetrics.density,
        isEnabled = { quickGestureEnabled(it) },
        onGesture = { gesture -> post { onQuickGesture(gesture) } },
    )

    private val quickGestures = fr.pilmil.esquisse.input.QuickGestureDetector(
        dpToPx = context.resources.displayMetrics.density,
        onGesture = { g -> post { onQuickGesture(g) } },
    ).apply { isEnabled = { quickGestureEnabled(it) } }

    private val quickGestureTick = Runnable { quickGestures.tick(System.nanoTime() / 1_000_000.0) }

    private fun observeQuickGesture(event: MotionEvent) {
        val masked = event.actionMasked
        val lifting = masked == MotionEvent.ACTION_POINTER_UP
        val allUp = masked == MotionEvent.ACTION_UP || masked == MotionEvent.ACTION_CANCEL
        val liftIdx = if (lifting) event.actionIndex else -1
        var n = 0
        var sx = 0f
        var sy = 0f
        for (i in 0 until event.pointerCount) {
            if (i == liftIdx) continue
            sx += event.getX(i)
            sy += event.getY(i)
            n++
        }
        val count = if (allUp) 0 else n
        val cx = if (n > 0) sx / n else 0f
        val cy = if (n > 0) sy / n else 0f
        if (masked == MotionEvent.ACTION_CANCEL ||
            MotionEventConverter.isCanceled(event.flags) ||
            event.pointerCount >= 2 && (0 until event.pointerCount).any {
                MotionEventConverter.toPointerTool(event, it).isStylusOrEraser()
            }
        ) {
            removeCallbacks(quickGestureTick)
            quickGestures.cancel()
            return
        }
        val span = if (count == 2) {
            val first = if (liftIdx == 0) 1 else 0
            val second = if (liftIdx == 2 || liftIdx == -1) 1 else 2
            kotlin.math.hypot(event.getX(first) - event.getX(second), event.getY(first) - event.getY(second))
        } else 0f
        quickGestures.onEvent(MotionEventConverter.eventTimeMs(event), count, cx, cy, allUp, span)
        if (masked == MotionEvent.ACTION_POINTER_DOWN && count == 2 || lifting && count == 2) {
            removeCallbacks(quickGestureTick)
            postDelayed(quickGestureTick, (fr.pilmil.esquisse.input.QuickGestureDetector.HOLD_MS + 20).toLong())
        }
    }

    /** État du curseur de survol stylet (`ACTION_HOVER_*`), observé uniquement en phase Draw. */
    val hoverCursorState = fr.pilmil.esquisse.input.HoverCursorState()
    var hoverCursorEnabled: Boolean = true
        set(value) {
            field = value
            if (!value) hoverCursorState.hide()
        }

    override fun onHoverEvent(event: MotionEvent): Boolean {
        if (!hoverCursorEnabled) {
            hoverCursorState.hide()
            return super.onHoverEvent(event)
        }
        val toolType = event.getToolType(0)
        when (event.actionMasked) {
            MotionEvent.ACTION_HOVER_ENTER,
            MotionEvent.ACTION_HOVER_MOVE,
            -> {
                hoverCursorState.update(
                    x = event.x,
                    y = event.y,
                    toolType = toolType,
                    tilt = MotionEventConverter.sanitizeAngle(event.getAxisValue(MotionEvent.AXIS_TILT, 0)),
                    orientation = MotionEventConverter.sanitizeAngle(event.getOrientation(0)),
                )
            }
            MotionEvent.ACTION_HOVER_EXIT -> hoverCursorState.hide()
        }
        return super.onHoverEvent(event)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (event.actionMasked == MotionEvent.ACTION_DOWN || event.actionMasked == MotionEvent.ACTION_CANCEL) {
            hoverCursorState.hide()
        }
        val action = MotionEventConverter.toTouchAction(event, activePointerId) ?: return super.onTouchEvent(event)
        InputProbe.onTouch(event, display)
        observeQuickGesture(event)
        val reserveForEdgeSwipe = when (action) {
            TouchAction.DOWN -> interactionMode == InteractionMode.DRAW &&
                MotionEventConverter.toPointerTool(event, 0) == PointerTool.FINGER &&
                (arbiter.palmTouchMajorPx <= 0f || event.getTouchMajor(0) < arbiter.palmTouchMajorPx) &&
                edgeSwipe.begin(event.x, event.y, width.toFloat(), height.toFloat(), quickGesturesLeftHanded)
            TouchAction.MOVE -> {
                edgeSwipe.move(event.x, event.y)
                false
            }
            else -> {
                edgeSwipe.cancel()
                false
            }
        }
        if (action == TouchAction.DOWN) {
            requestUnbufferedDispatch(event)
            activePointerId = event.getPointerId(0)
            activeToolIsStylus = MotionEventConverter.toPointerTool(event, 0).isStylusOrEraser()
            val nowMonoMs = SystemClock.elapsedRealtime()
            downProvenanceInputFlags = MotionEventConverter.extractProvenanceInputFlags(context, event, 0)
            downProvenancePauseMs = if (lastStrokeEndMonoMs > 0L) {
                (nowMonoMs - lastStrokeEndMonoMs).coerceAtLeast(0L)
            } else {
                0L
            }
            downStrokeMonoMs = nowMonoMs
        }
        motionPredictor?.record(event)

        MotionEventConverter.resolveTwoPointers(event, action, pointerCoords)
        lastRawX = event.x
        lastRawY = event.y
        val mirrorW = if (mirror) width.toFloat() else -1f
        if (mirrorW >= 0f) {
            pointerCoords[0] = mirrorW - pointerCoords[0]
            pointerCoords[2] = mirrorW - pointerCoords[2]
        }
        val trackedIdx = if (activeStrokeTrack && activeToolIsStylus && activePointerId != MotionEvent.INVALID_POINTER_ID) {
            event.findPointerIndex(activePointerId).takeIf { it >= 0 } ?: 0
        } else {
            0
        }
        val primaryTool = MotionEventConverter.toPointerTool(event, trackedIdx)
        val pressure0 = MotionEventConverter.normalizePressure(event, trackedIdx, event.getPressure(trackedIdx), pressureCurve)
        val touchMajor0 = MotionEventConverter.sanitizeTouchMajor(event.getTouchMajor(trackedIdx))
        val tilt0 = MotionEventConverter.sanitizeAngle(event.getAxisValue(MotionEvent.AXIS_TILT, trackedIdx))
        val ori0 = MotionEventConverter.sanitizeAngle(event.getOrientation(trackedIdx))
        val secondaryTool = if (action == TouchAction.POINTER_DOWN) {
            MotionEventConverter.toPointerTool(event, event.actionIndex)
        } else {
            PointerTool.FINGER
        }
        val isActivePointerUp = action == TouchAction.POINTER_UP &&
            event.getPointerId(event.actionIndex) == activePointerId

        upScratch.clear()
        if (activeStrokeTrack && !fillPending && !arbiter.isPicking && !blockedStroke &&
            (action == TouchAction.UP || isActivePointerUp) &&
            !MotionEventConverter.isCanceled(event.flags) &&
            primaryTool != PointerTool.UNKNOWN
        ) {
            MotionEventConverter.extractSamplesInto(event, upScratch, trackedIdx, pressureCurve)
            if (mirrorW >= 0f) {
                for (i in 0 until upScratch.count) {
                    upScratch.floats[i * EsquisseConstants.SAMPLE_FLOAT_STRIDE] =
                        mirrorW - upScratch.floats[i * EsquisseConstants.SAMPLE_FLOAT_STRIDE]
                }
            }
        }

        // Lasso : Android regroupe plusieurs positions dans un MOVE ; les points historiques passent avant le point
        // courant (le pas minimal de 2,5 px d'écran est appliqué par la sélection).
        if (action == TouchAction.MOVE && arbiter.isLassoing) {
            val host = selectionHost
            if (host != null) {
                for (h in 0 until event.historySize) {
                    val hx = event.getHistoricalX(0, h).let { if (mirrorW >= 0f) mirrorW - it else it }
                    val c = activeTransform.screenToCanvas(hx, event.getHistoricalY(0, h))
                    host.lassoMove(c.x, c.y)
                }
            }
        }

        arbiter.onTouchEvent(
            action = action,
            pointerCount = event.pointerCount,
            tMs = MotionEventConverter.eventTimeMs(event),
            primaryTool = primaryTool,
            sx0 = if (activeStrokeTrack && activeToolIsStylus) {
                if (mirrorW >= 0f) mirrorW - event.getX(trackedIdx) else event.getX(trackedIdx)
            } else {
                pointerCoords[0]
            },
            sy0 = if (activeStrokeTrack && activeToolIsStylus) event.getY(trackedIdx) else pointerCoords[1],
            pressure0 = pressure0,
            touchMajor0 = touchMajor0,
            tilt0 = tilt0,
            orientation0 = ori0,
            sx1 = pointerCoords[2],
            sy1 = pointerCoords[3],
            isStylusPrimaryButton = MotionEventConverter.isStylusPrimaryButtonPressed(event),
            secondaryTool = secondaryTool,
            isActiveStrokePointerUp = isActivePointerUp,
            reserveForEdgeSwipe = reserveForEdgeSwipe,
            quickGestureConsumed = quickGestures.consumed,
        )
        upScratch.clear()

        if (action == TouchAction.MOVE && activeStrokeTrack &&
            (event.pointerCount == 1 || activeToolIsStylus || arbiter.isConstraining) &&
            primaryTool != PointerTool.UNKNOWN
        ) {
            // Rééchantillonnage : les échantillons vont au tampon, la file de commandes les reçoit à l'image (doFrame).
            val batch = if (useResampling) null else acquireBatch()
            val samples = batch?.samples ?: moveScratch
            MotionEventConverter.extractSamplesInto(event, samples, trackedIdx, pressureCurve)
            if (mirrorW >= 0f) {
                for (i in 0 until samples.count) {
                    samples.floats[i * EsquisseConstants.SAMPLE_FLOAT_STRIDE] =
                        mirrorW - samples.floats[i * EsquisseConstants.SAMPLE_FLOAT_STRIDE]
                }
            }
            if (batch != null) {
                val predEvent = motionPredictor?.predict()
                if (predEvent != null) {
                    MotionEventConverter.extractSamplesInto(predEvent, batch.predicted, 0, pressureCurve)
                    predEvent.recycle()
                }
            }
            val n = samples.count
            if (n > 0) {
                val b = (n - 1) * EsquisseConstants.SAMPLE_FLOAT_STRIDE
                lastStrokeSx = samples.floats[b]
                lastStrokeSy = samples.floats[b + 1]
                lastStrokePressure = samples.floats[b + 2]
                lastStrokeTouchMajor = samples.floats[b + 3]
                lastStrokeTilt = samples.floats[b + 4]
                lastStrokeOrientation = samples.floats[b + 5]
                lastStrokeTMs = samples.timestamps[n - 1]
            }
            if (batch != null) {
                if (useTipPrediction && batch.predicted.count == 0) {
                    // Points réels envoyés tout de suite ; la pointe prédite (affichage seul) part avec eux, sinon ce
                    // lot effacerait la prédiction posée par doFrame jusqu'à l'image suivante.
                    tipPredictor.add(batch.samples)
                    if (n > 0) {
                        val nowMs = System.nanoTime() / 1_000_000.0
                        tipPredictor.predict(nowMs, lastStrokeTMs, batch.predicted, nominalFrameMs())
                        lastPredictPushMs = nowMs
                    }
                    batch.hasPredictionUpdate = true
                    uiHadPredicted = batch.predicted.count > 0
                }
                commandQueue.add(batch)
                // L'image est demandée ici, pas seulement au vsync par doFrame : un fil UI en retard ne fige plus le
                // trait. Une seule demande en attente à la fois (drapeau frontRequested), la file ne grossit pas.
                requestFrontFrame()
            } else {
                resampler.push(moveScratch)
                if (useTipPrediction) tipPredictor.add(moveScratch)
            }
            ensureFrameCallback()
        }
        if (action == TouchAction.UP || action == TouchAction.CANCEL) {
            activePointerId = MotionEvent.INVALID_POINTER_ID
            activeToolIsStylus = false
        }
        return true
    }

    /** Lu aussi par le thread de rendu entre deux tâches. */
    @Volatile
    private var activeStrokeTrack = false
    private var downProvenanceInputFlags = 0
    private var downProvenancePauseMs = 0L
    private var downStrokeMonoMs = 0L
    private var strokeStartMonoMs = 0L
    private var lastStrokeEndMonoMs = 0L

    // Dernier échantillon brut envoyé au moteur (thread UI) : relancé par le battement quand le doigt ne bouge plus.
    private var lastStrokeSx = 0f
    private var lastStrokeSy = 0f
    private var lastStrokePressure = -1f
    private var lastStrokeTouchMajor = -1f
    private var lastStrokeTilt = 0f
    private var lastStrokeOrientation = 0f
    private var lastStrokeTMs = 0.0
    private var activePointerId = MotionEvent.INVALID_POINTER_ID
    private var activeToolIsStylus = false

    fun undo() {
        // Pendant une transformation, annuler / rétablir seraient refusés par le moteur (ES_ERR_STATE).
        if (arbiter.interaction == InteractionMode.TRANSFORM) return
        frontBufferedRenderer.execute {
            ensureDocumentAndGlOnGlThread()
            if (docOpened && glInitialized) {
                val rc = engine.undo()
                if (rc > 0) post { onHistoryActionConfirmed(true) }
                if (rc >= 0) refreshHistoryState()
            }
        }
        requestMulti("L992")
    }

    fun redo() {
        if (arbiter.interaction == InteractionMode.TRANSFORM) return
        frontBufferedRenderer.execute {
            ensureDocumentAndGlOnGlThread()
            if (docOpened && glInitialized) {
                val rc = engine.redo()
                if (rc > 0) post { onHistoryActionConfirmed(false) }
                if (rc >= 0) refreshHistoryState()
            }
        }
        requestMulti("L1013")
    }

    fun resetView() {
        if (width <= 0 || height <= 0) return
        val fitted = ViewTransform.fitToScreen(
            canvasWidth = engine.canvasWidth,
            canvasHeight = engine.canvasHeight,
            viewWidth = width,
            viewHeight = height,
        )
        activeTransform = fitted
        arbiter.transform = fitted
        hasUserTransform = true
        onTransformChanged(fitted)
        requestMulti("L1028")
    }

    /** Zoome autour du centre de la vue (raccourcis clavier +/-). */
    fun scaleViewBy(factor: Float) {
        if (width <= 0 || height <= 0 || !factor.isFinite() || factor <= 0f) return
        val cur = activeTransform
        val cx = width * 0.5f
        val cy = height * 0.5f
        val nextZoom = (cur.zoom * factor).coerceIn(ViewTransform.MIN_ZOOM, ViewTransform.MAX_ZOOM)
        val ratio = nextZoom / cur.zoom.coerceAtLeast(1e-4f)
        val next = cur.copy(
            zoom = nextZoom,
            panX = cx - (cx - cur.panX) * ratio,
            panY = cy - (cy - cur.panY) * ratio,
        ).clamped()
        activeTransform = next
        arbiter.transform = next
        hasUserTransform = true
        onTransformChanged(next)
        requestMulti("scaleViewBy")
    }

    fun onHostStart() {
        frontBufferedRenderer.execute {
            ensureDocumentAndGlOnGlThread()
        }
        requestMulti("L1035")
    }

    fun onHostStop(thumbFile: File? = null) {
        cancelIdleCommit()
        setDrawingFrameRate(false)
        stopFrameCallback()
        val latch = CountDownLatch(1)
        frontBufferedRenderer.execute {
            if (docOpened) {
                try {
                    engine.docCheckpoint()
                    if (thumbFile != null && glInitialized) {
                        saveThumbnailDirect(engine, thumbFile)
                    }
                } catch (t: Throwable) {
                    android.util.Log.w("EsquisseCanvasView", "Erreur checkpoint/thumbnail dans onHostStop", t)
                }
                engine.glRelease()
                glInitialized = false
            }
            latch.countDown()
        }
        latch.await(1500L, TimeUnit.MILLISECONDS)
    }

    fun checkpoint() {
        frontBufferedRenderer.execute {
            if (docOpened && glInitialized) {
                engine.docCheckpoint()
            }
        }
    }

    /**
     * Rendu d'une miniature du document via [EsquisseEngine.renderThumbnail], réduite
     * à [maxSide] pixels maximum (512 px par défaut).
     */
    fun captureThumbnail(maxSide: Int = 512, onResult: (Bitmap?) -> Unit) {
        if (destroyed) {
            onResult(null)
            return
        }
        frontBufferedRenderer.execute {
            ensureDocumentAndGlOnGlThread()
            if (!docOpened || !glInitialized) {
                post { onResult(null) }
                return@execute
            }
            try {
                val side = maxSide.coerceIn(1, 512)
                val raw = ByteArray(side * side * 4)
                val dims = engine.renderThumbnail(side, raw)
                if (dims != null && dims.first > 0 && dims.second > 0) {
                    val (w, h) = dims
                    val bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
                    bmp.copyPixelsFromBuffer(ByteBuffer.wrap(raw, 0, w * h * 4))
                    post { onResult(bmp) }
                } else {
                    post { onResult(null) }
                }
            } catch (t: Throwable) {
                android.util.Log.w("EsquisseCanvasView", "Erreur captureThumbnail", t)
                post { onResult(null) }
            }
        }
    }

    /**
     * Une tranche de la miniature en direct, d'environ [LIVE_THUMBNAIL_BUDGET_US] : un trait posé pendant ce temps
     * attend au plus sa fin. Rien n'est calculé si un trait est en cours ou attend, ni s'il faudrait attendre le GPU
     * (le travail de fond est alors relancé). Résultat : voir [EsquisseEngine.thumbnailStep], avec les dimensions
     * quand l'image est finie ; thread UI.
     */
    internal fun captureThumbnailStep(
        maxSide: Int,
        restart: Boolean,
        out: ByteArray,
        onResult: (rc: Int, width: Int, height: Int) -> Unit,
    ) {
        if (destroyed || activeStrokeTrack) {
            onResult(EsquisseConstants.ES_ERR_STATE, 0, 0)
            return
        }
        frontBufferedRenderer.execute {
            val idle = docOpened && glInitialized && !activeStrokeTrack && commandQueue.isEmpty()
            val rc = if (idle) {
                runCatching { engine.thumbnailStep(maxSide, restart, LIVE_THUMBNAIL_BUDGET_US, out) }
                    .getOrDefault(EsquisseConstants.ES_ERR_STATE)
            } else {
                EsquisseConstants.ES_ERR_STATE
            }
            val width = if (rc == EsquisseConstants.ES_OK) engine.lastWidth else 0
            val height = if (rc == EsquisseConstants.ES_OK) engine.lastHeight else 0
            post {
                if (rc < 0 && !activeStrokeTrack) scheduleIdleWork()
                onResult(rc, width, height)
            }
        }
    }

    private fun saveThumbnailDirect(engine: EsquisseEngine, target: File, maxSide: Int = 512) {
        val side = maxSide.coerceIn(1, 512)
        val raw = ByteArray(side * side * 4)
        val dims = engine.renderThumbnail(side, raw) ?: return
        val (w, h) = dims
        if (w <= 0 || h <= 0) return
        val bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        bmp.copyPixelsFromBuffer(ByteBuffer.wrap(raw, 0, w * h * 4))
        ThumbnailService.saveThumbnailBitmap(target, bmp)
        bmp.recycle()
    }

    fun onHostTrimMemory(level: Int) {
        val engineTrimLevel = when {
            level >= ComponentCallbacks2.TRIM_MEMORY_RUNNING_CRITICAL ->
                EsquisseConstants.TRIM_RUNNING_CRITICAL
            level >= ComponentCallbacks2.TRIM_MEMORY_RUNNING_LOW ->
                EsquisseConstants.TRIM_RUNNING_LOW
            else -> return
        }
        frontBufferedRenderer.execute {
            if (docOpened) {
                engine.trim(engineTrimLevel)
            }
        }
    }

    fun readProvenanceSummary(onResult: (ProvenanceSummary?) -> Unit) {
        runOnEngine { e ->
            val summary = e.provenanceGetSummary()
            post { onResult(summary) }
        }
    }

    private fun currentPlatformTag(): String {
        val abi = Build.SUPPORTED_ABIS.firstOrNull()?.lowercase() ?: return "android"
        return when {
            abi.startsWith("arm64") -> "android-arm64"
            abi.startsWith("armeabi") -> "android-armv7"
            abi == "x86_64" -> "android-x86_64"
            abi == "x86" -> "android-x86"
            else -> "android-$abi"
        }
    }

    fun releaseAll(thumbFile: File? = null) {
        cancelIdleCommit()
        setDrawingFrameRate(false)
        stopFrameCallback()
        if (destroyed) return
        destroyed = true
        val latch = CountDownLatch(1)
        frontBufferedRenderer.execute {
            if (docOpened) {
                try {
                    engine.docCheckpoint()
                    if (thumbFile != null && glInitialized) {
                        saveThumbnailDirect(engine, thumbFile)
                    }
                } catch (t: Throwable) {
                    android.util.Log.w("EsquisseCanvasView", "Erreur checkpoint/thumbnail dans releaseAll", t)
                }
                if (sessionOpened) {
                    val activeMs = (SystemClock.elapsedRealtime() - sessionOpenMonoMs).coerceAtLeast(0L)
                    engine.provenanceRecordSession(
                        event = EsquisseEngine.PROVENANCE_SESSION_CLOSE,
                        activeSessionMs = activeMs,
                        wallUtcEpochS = System.currentTimeMillis() / 1000L,
                        engineVersion = BuildConfig.VERSION_NAME,
                        platform = currentPlatformTag(),
                    )
                    sessionOpened = false
                }
                engine.docClose()
                docOpened = false
            }
            glInitialized = false
            engine.destroy()
            latch.countDown()
        }
        latch.await(1500L, TimeUnit.MILLISECONDS)
        holder.removeCallback(surfaceSizeCallback)
        glRenderer.unregisterEGLContextCallback(eglContextCallback)
        frontBufferedRenderer.release(true)
        glRenderer.stop(false)
    }
}

/**
 * Prédiction du tracé désactivée : au doigt, MotionEventPredictor est bruité ; filmé sur SM-T510, la pointe du trait
 * avançait par sauts et reculait (écart-type de la vitesse apparente 0,32 px/ms, 4 reculs sur un trait de 2 s) contre
 * un trait régulier sans prédiction (0,10 px/ms, aucun recul). Gain perdu : une image environ.
 */
private const val USE_MOTION_PREDICTION = false

/** PROTOTYPE : pointe prédite par [TipPredictor] (affichage seul), pour réduire la traîne derrière le doigt. */
private const val USE_TIP_PREDICTION = true

/**
 * Rééchantillonnage des échantillons de tracé au rythme de l'affichage (DisplayResampler) : Android livre 0 à 3
 * échantillons par image, et la pointe affichée recopiait cette irrégularité (avancée de 0,5x à 1,5x par image à
 * vitesse constante). Coût : un retard d'environ 1,25 intervalle d'échantillons.
 *
 * Désactivé (0.4.1) : le rééchantillonneur retenait aussi les points RÉELS, que seul doFrame (fil UI) relâchait ; un
 * fil UI occupé (recomposition, fondu des barres) ou un doFrame qui sautait la vidange figeait le trait, et tout
 * partait au lever (flushResampler). Les points réels vont maintenant au moteur dès réception ; la régularité de la
 * pointe repose sur [TipPredictor], qui ne touche que l'affichage. `reechant=1` dans diag.txt (variante mesure)
 * rétablit l'ancien chemin pour comparer.
 */
private const val USE_DISPLAY_RESAMPLING = false

/** Clé de diag.txt qui force la classe d'appareil (valeur texte, pas 0/1). */
private const val DIAG_PROFILE_KEY = "profil"

/** Lignes « clé=valeur » de diag.txt ; vide hors variante « mesure ». */
private fun readDiagFile(context: android.content.Context): Map<String, String> {
    if (!BuildConfig.DIAGNOSTIC_LOGS) return emptyMap()
    return runCatching {
        val f = java.io.File(context.getExternalFilesDir(null), "diag.txt")
        if (!f.exists()) return emptyMap()
        f.readLines().mapNotNull { line ->
            val parts = line.trim().split('=')
            if (parts.size == 2) parts[0].trim() to parts[1].trim() else null
        }.toMap().also { android.util.Log.i("EsqDiag", "interrupteurs $it") }
    }.getOrDefault(emptyMap())
}

/** Écart minimal sans événement tactile avant que le battement relance le dernier point (le 120 Hz envoie toutes les 8 ms). */
private const val HOLD_TICK_MIN_GAP_MS = 12.0

/**
 * Délai de calme avant de reporter le front buffer dans la couche multi-tampon. Mesuré sur SM-T510 : un trait commencé
 * pendant ce report attend 250 à 700 ms sa première image (et plus la feuille est chargée, plus c'est long). À 400 ms,
 * le report tombait pile au moment où l'on repose le doigt pour le trait suivant ; 2,5 s le renvoie aux vraies pauses.
 */
private const val IDLE_WORK_DELAY_MS = 120L
private const val LIVE_THUMBNAIL_BUDGET_US = 2_000

private const val IDLE_COMMIT_DELAY_MS = 2500L

/** Une demande de rendu multi-tampon restée sans rappel plus longtemps est considérée perdue. */
private const val MULTI_REQUEST_STALE_NS = 150_000_000L

/** Côté du pavé lu sous le doigt par la pipette (impair : un pixel central). */
const val PICKER_PATCH = 21

private const val FILL_TAP_SLOP_PX = 24f

@Composable
fun CanvasSurface(
    view: EsquisseCanvasView,
    modifier: Modifier = Modifier,
) {
    // Recrée l'AndroidView si l'instance change (ex. ouverture directe d'une variante).
    key(view) {
        AndroidView(
            factory = { view },
            modifier = modifier,
        )
    }
}
