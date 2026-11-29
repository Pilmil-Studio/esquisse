package fr.pilmil.esquisse.input

import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.hypot
import kotlin.math.max

enum class TouchAction {
    DOWN,
    POINTER_DOWN,
    MOVE,
    POINTER_UP,
    UP,
    CANCEL,
}

enum class PointerTool {
    FINGER,
    STYLUS,
    ERASER,
    UNKNOWN,
    ;

    fun isStylusOrEraser(): Boolean = this == STYLUS || this == ERASER
}

sealed interface GestureEvent {
    data object StrokeStarted : GestureEvent
    data object TwoFingerUndo : GestureEvent
    data object ThreeFingerRedo : GestureEvent
    data object CanvasTransformed : GestureEvent
    data object ViewReset : GestureEvent
    data object StylusDetected : GestureEvent
    data object PalmRejected : GestureEvent
    data object FingerIgnoredDuringStylus : GestureEvent
}

/**
 * Arbitre pur (sans dépendance Android) entre tracé provisoire et gestes multi-touch :
 * - annulation du trait provisoire (`onStrokeCancel`) si un second doigt arrive dans les 40 ms ;
 * - tap 2 doigts = annuler, tap 3 doigts = rétablir ;
 * - pincement / déplacement / rotation à 2 doigts ;
 * - double pincement rapide = réinitialiser la vue ;
 * - mode stylet uniquement, gomme arrière / bouton stylet, rejet de paume et rejet des doigts
 *   pendant un tracé au stylet ;
 * - appui long immobile (pipette) : le trait provisoire est annulé, puis la pipette suit le doigt jusqu'au lever.
 *   L'arbitre n'a pas d'horloge : l'hôte appelle [onLongPressTimeout] après [longPressMs].
 */
class GestureArbiter(
    private val listener: Listener,
    initialTransform: ViewTransform = ViewTransform(),
    private val cancelWindowMs: Double = DEFAULT_CANCEL_WINDOW_MS,
    private val tapMaxDurationMs: Double = DEFAULT_TAP_MAX_DURATION_MS,
    private val tapMaxMovePx: Float = DEFAULT_TAP_MAX_MOVE_PX,
    private val doublePinchWindowMs: Double = DEFAULT_DOUBLE_PINCH_WINDOW_MS,
    private val doublePinchSingleMaxMs: Double = DEFAULT_DOUBLE_PINCH_SINGLE_MAX_MS,
    private val doublePinchMinScaleDelta: Float = DEFAULT_DOUBLE_PINCH_MIN_SCALE_DELTA,
    var palmTouchMajorPx: Float = DEFAULT_PALM_TOUCH_MAJOR_PX,
    var stylusOnly: Boolean = false,
    var allowUndoRedoGestures: Boolean = true,
    val longPressMs: Double = DEFAULT_LONG_PRESS_MS,
    val longPressSlopPx: Float = DEFAULT_LONG_PRESS_SLOP_PX,
) {
    interface Listener {
        fun onStrokeBegin(
            sx: Float,
            sy: Float,
            tMs: Double,
            pressure: Float,
            touchMajor: Float,
            tilt: Float,
            orientation: Float,
            isEraser: Boolean,
        )

        fun onStrokeMove()
        fun onStrokeEnd()
        fun onStrokeCancel()
        fun onTransformChanged(transform: ViewTransform)
        fun onUndo()
        fun onRedo()
        fun onResetView()

        /** L'appui long a annulé le trait provisoire : la pipette commence en ([sx], [sy]). */
        fun onPickerBegin(sx: Float, sy: Float) = Unit
        fun onPickerMove(sx: Float, sy: Float) = Unit

        /** Lever du doigt : la couleur sous ([sx], [sy]) devient active. */
        fun onPickerEnd(sx: Float, sy: Float) = Unit
        fun onPickerCancel() = Unit
    }

    private enum class Mode { IDLE, STROKE, MULTITOUCH, IGNORED, PICKER }

    var transform: ViewTransform = initialTransform
        set(value) {
            field = value.clamped()
        }

    var gestureEventObserver: ((GestureEvent) -> Unit)? = null

    private var mode = Mode.IDLE
    private var activeStrokeTool = PointerTool.UNKNOWN
    private var strokeStartMs = 0.0
    private var maxPointersInGesture = 0
    private var gestureDownMs = 0.0
    private var totalMoveDistPx = 0f

    // Appui long : position du toucher initial et dernière position connue ; armé tant que le doigt reste dans la zone morte.
    private var pressX = 0f
    private var pressY = 0f
    private var lastX = 0f
    private var lastY = 0f
    private var longPressArmed = false

    private var prevMidX = 0f
    private var prevMidY = 0f
    private var prevSpan = 1f
    private var prevAngle = 0f

    private var pinchStartSpan = 1f
    private var pinchMaxScaleDeviation = 0f
    private var lastQuickPinchEndMs = -1.0

    val isDrawingStroke: Boolean
        get() = mode == Mode.STROKE

    val isPicking: Boolean
        get() = mode == Mode.PICKER

    /**
     * Appelé par l'hôte [longPressMs] après le toucher. Bascule en pipette si le doigt n'a pas quitté la zone morte.
     * Renvoie true si la pipette a démarré.
     */
    fun onLongPressTimeout(tMs: Double): Boolean {
        if (mode != Mode.STROKE || !longPressArmed || tMs - strokeStartMs < longPressMs) return false
        longPressArmed = false
        mode = Mode.PICKER
        listener.onStrokeCancel()
        listener.onPickerBegin(lastX, lastY)
        return true
    }

    fun resetState() {
        longPressArmed = false
        mode = Mode.IDLE
        activeStrokeTool = PointerTool.UNKNOWN
        maxPointersInGesture = 0
        totalMoveDistPx = 0f
        pinchMaxScaleDeviation = 0f
    }

    fun onTouchEvent(
        action: TouchAction,
        pointerCount: Int,
        tMs: Double,
        primaryTool: PointerTool,
        sx0: Float,
        sy0: Float,
        pressure0: Float = -1f,
        touchMajor0: Float = -1f,
        tilt0: Float = 0f,
        orientation0: Float = 0f,
        sx1: Float = 0f,
        sy1: Float = 0f,
        isStylusPrimaryButton: Boolean = false,
        secondaryTool: PointerTool = PointerTool.FINGER,
        isActiveStrokePointerUp: Boolean = false,
    ) {
        when (action) {
            TouchAction.DOWN -> {
                maxPointersInGesture = 1
                gestureDownMs = tMs
                totalMoveDistPx = 0f
                pinchMaxScaleDeviation = 0f

                if (primaryTool.isStylusOrEraser()) {
                    gestureEventObserver?.invoke(GestureEvent.StylusDetected)
                }

                val rejectedPalm = primaryTool == PointerTool.FINGER &&
                    touchMajor0 > 0f && palmTouchMajorPx > 0f && touchMajor0 >= palmTouchMajorPx
                val rejectedFinger = stylusOnly && primaryTool == PointerTool.FINGER
                if (rejectedPalm || rejectedFinger) {
                    mode = Mode.IGNORED
                    activeStrokeTool = PointerTool.UNKNOWN
                    if (rejectedPalm) {
                        gestureEventObserver?.invoke(GestureEvent.PalmRejected)
                    }
                    return
                }

                mode = Mode.STROKE
                activeStrokeTool = primaryTool
                strokeStartMs = tMs
                val useEraser = primaryTool == PointerTool.ERASER ||
                    (primaryTool == PointerTool.STYLUS && isStylusPrimaryButton)
                pressX = sx0
                pressY = sy0
                lastX = sx0
                lastY = sy0
                longPressArmed = !useEraser
                listener.onStrokeBegin(
                    sx = sx0,
                    sy = sy0,
                    tMs = tMs,
                    pressure = pressure0,
                    touchMajor = touchMajor0,
                    tilt = tilt0,
                    orientation = orientation0,
                    isEraser = useEraser,
                )
                gestureEventObserver?.invoke(GestureEvent.StrokeStarted)
            }

            TouchAction.POINTER_DOWN -> {
                if (secondaryTool.isStylusOrEraser()) {
                    gestureEventObserver?.invoke(GestureEvent.StylusDetected)
                }
                // Tout contact doigt pendant un tracé au stylet est ignoré.
                if ((mode == Mode.STROKE || mode == Mode.PICKER) && activeStrokeTool.isStylusOrEraser() &&
                    !secondaryTool.isStylusOrEraser()
                ) {
                    gestureEventObserver?.invoke(GestureEvent.FingerIgnoredDuringStylus)
                    return
                }

                maxPointersInGesture = max(maxPointersInGesture, pointerCount)
                longPressArmed = false
                if (mode == Mode.PICKER) {
                    listener.onPickerCancel()
                    activeStrokeTool = PointerTool.UNKNOWN
                    mode = Mode.MULTITOUCH
                } else if (mode == Mode.STROKE) {
                    if (tMs - strokeStartMs <= cancelWindowMs) {
                        listener.onStrokeCancel()
                    } else {
                        listener.onStrokeEnd()
                    }
                    activeStrokeTool = PointerTool.UNKNOWN
                    mode = Mode.MULTITOUCH
                } else if (mode == Mode.IGNORED && pointerCount >= 2) {
                    mode = Mode.MULTITOUCH
                }

                if (mode == Mode.MULTITOUCH && pointerCount >= 2) {
                    updateTwoFingerBaseline(sx0, sy0, sx1, sy1)
                    if (pointerCount == 2) {
                        pinchStartSpan = prevSpan
                        pinchMaxScaleDeviation = 0f
                    }
                }
            }

            TouchAction.POINTER_UP -> {
                if (mode == Mode.PICKER) {
                    if (isActiveStrokePointerUp) {
                        listener.onPickerEnd(lastX, lastY)
                        activeStrokeTool = PointerTool.UNKNOWN
                        mode = Mode.IGNORED
                    }
                    return
                }
                if (mode == Mode.STROKE && activeStrokeTool.isStylusOrEraser()) {
                    if (isActiveStrokePointerUp) {
                        listener.onStrokeEnd()
                        activeStrokeTool = PointerTool.UNKNOWN
                        mode = Mode.IGNORED
                    }
                    return
                }
                if (mode == Mode.MULTITOUCH && pointerCount - 1 == 2) {
                    updateTwoFingerBaseline(sx0, sy0, sx1, sy1)
                }
            }

            TouchAction.MOVE -> {
                if (mode == Mode.STROKE || mode == Mode.PICKER) {
                    lastX = sx0
                    lastY = sy0
                    if (longPressArmed && hypot(sx0 - pressX, sy0 - pressY) > longPressSlopPx) {
                        longPressArmed = false
                    }
                }
                if (mode == Mode.PICKER) {
                    listener.onPickerMove(sx0, sy0)
                } else if (mode == Mode.STROKE && activeStrokeTool.isStylusOrEraser()) {
                    listener.onStrokeMove()
                } else if (mode == Mode.STROKE && pointerCount == 1) {
                    if (primaryTool == PointerTool.FINGER &&
                        touchMajor0 > 0f && palmTouchMajorPx > 0f && touchMajor0 >= palmTouchMajorPx
                    ) {
                        if (tMs - strokeStartMs <= cancelWindowMs) {
                            listener.onStrokeCancel()
                        } else {
                            listener.onStrokeEnd()
                        }
                        activeStrokeTool = PointerTool.UNKNOWN
                        mode = Mode.IGNORED
                        gestureEventObserver?.invoke(GestureEvent.PalmRejected)
                        return
                    }
                    listener.onStrokeMove()
                } else if (mode == Mode.MULTITOUCH && pointerCount == 2 && maxPointersInGesture == 2) {
                    val midX = (sx0 + sx1) * 0.5f
                    val midY = (sy0 + sy1) * 0.5f
                    val span = hypot(sx1 - sx0, sy1 - sy0).coerceAtLeast(1f)
                    val angle = atan2(sy1 - sy0, sx1 - sx0)

                    val dx = midX - prevMidX
                    val dy = midY - prevMidY
                    totalMoveDistPx += hypot(dx, dy)

                    val scaleFactor = span / prevSpan
                    var dAngle = angle - prevAngle
                    if (dAngle > PI) dAngle -= (2.0 * PI).toFloat()
                    if (dAngle < -PI) dAngle += (2.0 * PI).toFloat()

                    val scaleFromStart = span / pinchStartSpan.coerceAtLeast(1f)
                    pinchMaxScaleDeviation = max(pinchMaxScaleDeviation, abs(scaleFromStart - 1f))

                    transform = transform.applyTwoFingerGesture(
                        prevMidX = prevMidX,
                        prevMidY = prevMidY,
                        midX = midX,
                        midY = midY,
                        scaleFactor = scaleFactor,
                        deltaAngleRad = dAngle,
                    )

                    prevMidX = midX
                    prevMidY = midY
                    prevSpan = span
                    prevAngle = angle

                    listener.onTransformChanged(transform)
                    gestureEventObserver?.invoke(GestureEvent.CanvasTransformed)
                }
            }

            TouchAction.UP, TouchAction.CANCEL -> {
                val isCancel = action == TouchAction.CANCEL
                longPressArmed = false
                if (mode == Mode.PICKER) {
                    if (isCancel) listener.onPickerCancel() else listener.onPickerEnd(sx0, sy0)
                } else if (mode == Mode.STROKE) {
                    if (isCancel) {
                        listener.onStrokeCancel()
                    } else {
                        listener.onStrokeEnd()
                    }
                } else if (mode == Mode.MULTITOUCH && !isCancel) {
                    val duration = tMs - gestureDownMs
                    val isTap = duration <= tapMaxDurationMs &&
                        (maxPointersInGesture >= 3 ||
                            (totalMoveDistPx < tapMaxMovePx &&
                                pinchMaxScaleDeviation < DEFAULT_TAP_MAX_SCALE_DELTA))

                    if (isTap && maxPointersInGesture == 2) {
                        lastQuickPinchEndMs = -1.0
                        if (allowUndoRedoGestures) {
                            listener.onUndo()
                            gestureEventObserver?.invoke(GestureEvent.TwoFingerUndo)
                        }
                    } else if (isTap && maxPointersInGesture >= 3) {
                        lastQuickPinchEndMs = -1.0
                        if (allowUndoRedoGestures) {
                            listener.onRedo()
                            gestureEventObserver?.invoke(GestureEvent.ThreeFingerRedo)
                        }
                    } else if (maxPointersInGesture == 2 &&
                        duration <= doublePinchSingleMaxMs &&
                        pinchMaxScaleDeviation >= doublePinchMinScaleDelta
                    ) {
                        if (lastQuickPinchEndMs >= 0.0 &&
                            (tMs - lastQuickPinchEndMs) <= doublePinchWindowMs
                        ) {
                            lastQuickPinchEndMs = -1.0
                            listener.onResetView()
                            gestureEventObserver?.invoke(GestureEvent.ViewReset)
                        } else {
                            lastQuickPinchEndMs = tMs
                        }
                    } else {
                        lastQuickPinchEndMs = -1.0
                    }
                }
                activeStrokeTool = PointerTool.UNKNOWN
                mode = Mode.IDLE
            }
        }
    }

    private fun updateTwoFingerBaseline(sx0: Float, sy0: Float, sx1: Float, sy1: Float) {
        prevMidX = (sx0 + sx1) * 0.5f
        prevMidY = (sy0 + sy1) * 0.5f
        prevSpan = hypot(sx1 - sx0, sy1 - sy0).coerceAtLeast(1f)
        prevAngle = atan2(sy1 - sy0, sx1 - sx0)
    }

    companion object {
        const val DEFAULT_CANCEL_WINDOW_MS = 40.0
        const val DEFAULT_TAP_MAX_DURATION_MS = 350.0
        const val DEFAULT_TAP_MAX_MOVE_PX = 40f
        const val DEFAULT_TAP_MAX_SCALE_DELTA = 0.08f
        const val DEFAULT_DOUBLE_PINCH_WINDOW_MS = 500.0
        const val DEFAULT_DOUBLE_PINCH_SINGLE_MAX_MS = 400.0
        const val DEFAULT_DOUBLE_PINCH_MIN_SCALE_DELTA = 0.15f
        const val DEFAULT_LONG_PRESS_MS = 450.0
        const val DEFAULT_LONG_PRESS_SLOP_PX = 20f
        const val DEFAULT_PALM_THRESHOLD_MM = 3.5f
        const val DEFAULT_PALM_TOUCH_MAJOR_PX = 180f

        /** Convertit un diamètre physique en millimètres vers des pixels d'écran. */
        fun mmToPx(mm: Float, xdpi: Float): Float {
            val safeDpi = if (xdpi.isFinite() && xdpi > 0f) xdpi else 160f
            return mm.coerceAtLeast(0.5f) * (safeDpi / 25.4f)
        }
    }
}
