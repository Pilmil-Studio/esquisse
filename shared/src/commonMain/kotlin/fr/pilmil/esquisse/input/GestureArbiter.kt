package fr.pilmil.esquisse.input

import fr.pilmil.esquisse.engine.EsquisseConstants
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

/**
 * Ce que fait un doigt posé sur la toile : tracer un trait, entourer une zone (sélection) ou agir sur la sélection
 * soulevée (transformation). Dans les deux derniers modes le doigt ne dessine jamais.
 */
enum class InteractionMode {
    DRAW,
    SELECT,
    TRANSFORM,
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
 * - mode « sélection » : un doigt trace le contour du lasso (jamais un trait), deux doigts naviguent dans la vue ;
 * - mode « transformation » : un doigt déplace la sélection ou tire une poignée (l'hôte teste ce qui est touché), deux
 *   doigts la transforment (la vue ne bouge pas), tape à 2 ou 3 doigts = annuler la transformation ;
 * - appui long immobile (pipette) : le trait provisoire est annulé, puis la pipette suit le doigt jusqu'au lever.
 *   L'arbitre n'a pas d'horloge : l'hôte appelle [onLongPressTimeout] après [longPressMs].
 *   Règle d'arbitrage : immobile depuis la pose (tremblement toléré dans [longPressSlopPx]) -> pipette ;
 *   dès que le doigt a tracé au-delà, la pipette est désarmée pour ce toucher et c'est le moteur qui prend le relais
 *   (rattrapage du doigt immobile, puis QuickShape à 1 s). Pendant [longPressSettleMs] après la pose, le doigt qui
 *   s'écrase et glisse un peu ne compte pas : le point d'ancrage suit le doigt.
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
    var allowQuickPinchReset: Boolean = false,
    val longPressMs: Double = DEFAULT_LONG_PRESS_MS,
    val longPressSlopPx: Float = DEFAULT_LONG_PRESS_SLOP_PX,
    val longPressSettleMs: Double = DEFAULT_LONG_PRESS_SETTLE_MS,
    val quickShapeHoldMs: Double = DEFAULT_QUICKSHAPE_HOLD_MS,
    private val usePalmContactGrowth: Boolean = false,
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

        /** Le doigt est resté immobile [quickShapeHoldMs] après avoir tracé : le moteur redresse la forme (retour haptique). */
        fun onShapeHold() = Unit

        /** Un second doigt verrouille la forme jusqu'à la fin du trait : 15°, cercle, carré. */
        fun onStrokeConstrain(constrained: Boolean) = Unit

        // ---- Mode sélection : coordonnées d'écran du doigt, l'hôte les passe en coordonnées de toile ----
        fun onLassoBegin(sx: Float, sy: Float) = Unit
        fun onLassoMove(sx: Float, sy: Float) = Unit

        /** Lever du doigt : le contour se ferme tout seul. */
        fun onLassoEnd() = Unit

        /** Second doigt, annulation du système ou rejet : le contour en cours est abandonné. */
        fun onLassoCancel() = Unit

        // ---- Mode transformation ----

        /** Un doigt est posé en ([sx], [sy]) ; l'hôte décide s'il touche le cadre (déplacement ou poignée). */
        fun onTransformDown(sx: Float, sy: Float) = Unit
        fun onTransformDragMove(sx: Float, sy: Float) = Unit

        /** Lever du doigt, ou arrivée d'un second doigt : le glisser à un doigt s'arrête. */
        fun onTransformDragEnd() = Unit

        /** Le doigt est resté immobile [longPressMs] sur place : mise à l'échelle libre des poignées d'angle. */
        fun onTransformLongPress() = Unit

        /** Deux doigts : déplacement du milieu, facteur d'échelle et rotation depuis la dernière image (coordonnées d'écran). */
        fun onTransformPinch(
            prevMidX: Float,
            prevMidY: Float,
            midX: Float,
            midY: Float,
            scaleFactor: Float,
            deltaAngleRad: Float,
        ) = Unit

        /** Tape à 2 ou 3 doigts : annuler la transformation. */
        fun onTransformCancelRequest() = Unit
    }

    private enum class Mode { IDLE, STROKE, MULTITOUCH, IGNORED, PICKER, LASSO, XFORM_DRAG }

    /** Mode de l'interface ; l'hôte le fixe quand la sélection ou la transformation commence ou finit. */
    var interaction: InteractionMode = InteractionMode.DRAW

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
    private var downX = 0f
    private var downY = 0f
    private var pressX = 0f
    private var pressY = 0f
    private var lastX = 0f
    private var lastY = 0f
    private var longPressArmed = false
    private var initialTouchMajorPx = 0f
    private var fingerMovedFromDown = false

    // Maintien après tracé (QuickShape) : dernier mouvement notable et état de la contrainte par un second doigt.
    private var motionAnchorX = 0f
    private var motionAnchorY = 0f
    private var lastMotionMs = 0.0
    private var shapeHeld = false
    private var constraining = false

    /** Posé par l'hôte quand le moteur a réellement reconnu une forme (es_stroke_shape_state = 1). */
    var shapeRecognized = false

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

    /** Un contour de sélection est en cours de tracé (l'hôte y ajoute les points historiques des MotionEvent). */
    val isLassoing: Boolean
        get() = mode == Mode.LASSO

    /** Un second doigt contraint la forme : le premier doigt continue d'envoyer ses points au moteur. */
    val isConstraining: Boolean
        get() = constraining && mode == Mode.STROKE

    /**
     * Appelé par l'hôte [longPressMs] après le toucher. Bascule en pipette si le doigt n'a pas quitté la zone morte.
     * Renvoie true si la pipette a démarré.
     */
    fun onLongPressTimeout(tMs: Double): Boolean {
        if (mode == Mode.XFORM_DRAG && longPressArmed && tMs - strokeStartMs >= longPressMs) {
            longPressArmed = false
            listener.onTransformLongPress()
            return true
        }
        if (mode != Mode.STROKE || !longPressArmed || tMs - strokeStartMs < longPressMs) return false
        longPressArmed = false
        mode = Mode.PICKER
        listener.onStrokeCancel()
        listener.onPickerBegin(lastX, lastY)
        return true
    }

    /**
     * Battement de l'hôte (une image) sans nouvel événement tactile : Android n'envoie plus d'ACTION_MOVE quand le doigt
     * est parfaitement immobile, mais le maintien doit quand même aboutir. Équivalent d'un MOVE à la dernière position.
     */
    fun onHoldTick(tMs: Double) {
        if (mode == Mode.STROKE) updateHold(lastX, lastY, tMs)
    }

    private fun updateHold(sx: Float, sy: Float, tMs: Double) {
        val moved = hypot(sx - motionAnchorX, sy - motionAnchorY) > longPressSlopPx * 0.25f
        if (moved && (!shapeHeld || !shapeRecognized)) {
            // Le doigt rebouge : un maintien non reconnu par le moteur est abandonné, le délai repart de zéro.
            shapeHeld = false
            motionAnchorX = sx
            motionAnchorY = sy
            lastMotionMs = tMs
        } else if (!shapeHeld && tMs - lastMotionMs >= quickShapeHoldMs && tMs - strokeStartMs > quickShapeHoldMs &&
            !longPressArmed
        ) {
            shapeHeld = true
            listener.onShapeHold()
        }
    }

    fun resetState() {
        longPressArmed = false
        shapeHeld = false
        shapeRecognized = false
        constraining = false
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
        reserveForEdgeSwipe: Boolean = false,
        quickGestureConsumed: Boolean = false,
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
                if (rejectedPalm || rejectedFinger || reserveForEdgeSwipe) {
                    mode = Mode.IGNORED
                    activeStrokeTool = PointerTool.UNKNOWN
                    if (rejectedPalm) {
                        gestureEventObserver?.invoke(GestureEvent.PalmRejected)
                    }
                    return
                }

                if (interaction == InteractionMode.SELECT) {
                    mode = Mode.LASSO
                    activeStrokeTool = primaryTool
                    lastX = sx0
                    lastY = sy0
                    listener.onLassoBegin(sx0, sy0)
                    return
                }
                if (interaction == InteractionMode.TRANSFORM) {
                    mode = Mode.XFORM_DRAG
                    activeStrokeTool = primaryTool
                    strokeStartMs = tMs
                    downX = sx0
                    downY = sy0
                    pressX = sx0
                    pressY = sy0
                    lastX = sx0
                    lastY = sy0
                    longPressArmed = true
                    listener.onTransformDown(sx0, sy0)
                    return
                }

                mode = Mode.STROKE
                activeStrokeTool = primaryTool
                strokeStartMs = tMs
                initialTouchMajorPx = touchMajor0
                fingerMovedFromDown = false
                val useEraser = primaryTool == PointerTool.ERASER ||
                    (primaryTool == PointerTool.STYLUS && isStylusPrimaryButton)
                downX = sx0
                downY = sy0
                pressX = sx0
                pressY = sy0
                motionAnchorX = sx0
                motionAnchorY = sy0
                lastMotionMs = tMs
                shapeHeld = false
                shapeRecognized = false
                constraining = false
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
                if ((mode == Mode.STROKE || mode == Mode.PICKER || mode == Mode.LASSO || mode == Mode.XFORM_DRAG) &&
                    activeStrokeTool.isStylusOrEraser() &&
                    !secondaryTool.isStylusOrEraser()
                ) {
                    gestureEventObserver?.invoke(GestureEvent.FingerIgnoredDuringStylus)
                    return
                }

                // Second doigt pendant un maintien (forme redressée ou en cours d'édition) : contrainte, ni annuler ni zoom.
                if (mode == Mode.STROKE && !activeStrokeTool.isStylusOrEraser() && pointerCount == 2 &&
                    (shapeHeld || tMs - lastMotionMs >= quickShapeHoldMs)
                ) {
                    shapeHeld = true
                    constraining = true
                    longPressArmed = false
                    listener.onStrokeConstrain(true)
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
                } else if (mode == Mode.LASSO) {
                    // Un contour ne se fait pas à deux doigts : le second doigt l'abandonne et navigue dans la vue.
                    listener.onLassoCancel()
                    activeStrokeTool = PointerTool.UNKNOWN
                    mode = Mode.MULTITOUCH
                } else if (mode == Mode.XFORM_DRAG) {
                    listener.onTransformDragEnd()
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
                if (mode == Mode.STROKE && constraining) {
                    constraining = false
                    if (isActiveStrokePointerUp) {
                        listener.onStrokeEnd()
                        activeStrokeTool = PointerTool.UNKNOWN
                        mode = Mode.IGNORED
                    }
                    return
                }
                if (mode == Mode.PICKER) {
                    if (isActiveStrokePointerUp) {
                        listener.onPickerEnd(lastX, lastY)
                        activeStrokeTool = PointerTool.UNKNOWN
                        mode = Mode.IGNORED
                    }
                    return
                }
                if ((mode == Mode.LASSO || mode == Mode.XFORM_DRAG) && activeStrokeTool.isStylusOrEraser()) {
                    if (isActiveStrokePointerUp) {
                        if (mode == Mode.LASSO) listener.onLassoEnd() else listener.onTransformDragEnd()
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
                    if (mode == Mode.STROKE) {
                        // Maintien : le doigt reste dans la zone de tremblement ; ~1 s plus tard le moteur redresse la forme.
                        updateHold(sx0, sy0, tMs)
                    }
                    if (longPressArmed) {
                        if (tMs - strokeStartMs < longPressSettleMs) {
                            // Pose du doigt : la surface de contact s'étale et le centre glisse ; on réancre tant que
                            // le doigt reste près du point de pose (sinon c'est un tracé, la pipette est désarmée).
                            if (hypot(sx0 - downX, sy0 - downY) <= longPressSlopPx) {
                                pressX = sx0
                                pressY = sy0
                            } else {
                                longPressArmed = false
                            }
                        } else if (hypot(sx0 - pressX, sy0 - pressY) > longPressSlopPx) {
                            longPressArmed = false
                        }
                    }
                }
                if (mode == Mode.LASSO) {
                    lastX = sx0
                    lastY = sy0
                    listener.onLassoMove(sx0, sy0)
                } else if (mode == Mode.XFORM_DRAG) {
                    lastX = sx0
                    lastY = sy0
                    // Même règle de zone morte que l'appui long de la pipette : un doigt qui glisse n'est pas un appui long.
                    if (longPressArmed && hypot(sx0 - pressX, sy0 - pressY) > longPressSlopPx) longPressArmed = false
                    listener.onTransformDragMove(sx0, sy0)
                } else if (mode == Mode.PICKER) {
                    listener.onPickerMove(sx0, sy0)
                } else if (mode == Mode.STROKE && activeStrokeTool.isStylusOrEraser()) {
                    listener.onStrokeMove()
                } else if (mode == Mode.STROKE && (pointerCount == 1 || constraining)) {
                    // Passée la pose, un doigt immobile qui appuie plus fort peut chercher la pipette.
                    val provisional = tMs - strokeStartMs <= cancelWindowMs
                    val pressingStill = longPressArmed && !provisional
                    if (primaryTool == PointerTool.FINGER && !pressingStill && palmTouchMajorPx > 0f &&
                        (touchMajor0 >= palmTouchMajorPx ||
                            usePalmContactGrowth && provisional && !constraining &&
                            spreadsInPlace(sx0, sy0, touchMajor0))
                    ) {
                        if (provisional) listener.onStrokeCancel() else listener.onStrokeEnd()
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

                    val oldMidX = prevMidX
                    val oldMidY = prevMidY
                    prevMidX = midX
                    prevMidY = midY
                    prevSpan = span
                    prevAngle = angle

                    if (interaction == InteractionMode.TRANSFORM) {
                        // Deux doigts agissent sur la sélection soulevée, la vue ne bouge pas.
                        listener.onTransformPinch(oldMidX, oldMidY, midX, midY, scaleFactor, dAngle)
                    } else {
                        transform = transform.applyTwoFingerGesture(
                            prevMidX = oldMidX,
                            prevMidY = oldMidY,
                            midX = midX,
                            midY = midY,
                            scaleFactor = scaleFactor,
                            deltaAngleRad = dAngle,
                        )
                        listener.onTransformChanged(transform)
                        gestureEventObserver?.invoke(GestureEvent.CanvasTransformed)
                    }
                }
            }

            TouchAction.UP, TouchAction.CANCEL -> {
                val isCancel = action == TouchAction.CANCEL
                longPressArmed = false
                constraining = false
                shapeHeld = false
                shapeRecognized = false
                if (mode == Mode.PICKER) {
                    if (isCancel) listener.onPickerCancel() else listener.onPickerEnd(sx0, sy0)
                } else if (mode == Mode.STROKE) {
                    if (isCancel) {
                        listener.onStrokeCancel()
                    } else {
                        listener.onStrokeEnd()
                    }
                } else if (mode == Mode.LASSO) {
                    if (isCancel) listener.onLassoCancel() else listener.onLassoEnd()
                } else if (mode == Mode.XFORM_DRAG) {
                    listener.onTransformDragEnd()
                } else if (mode == Mode.MULTITOUCH && !isCancel && !quickGestureConsumed) {
                    val duration = tMs - gestureDownMs
                    val isTap = duration <= tapMaxDurationMs &&
                        (maxPointersInGesture >= 3 ||
                            (totalMoveDistPx < tapMaxMovePx &&
                                pinchMaxScaleDeviation < DEFAULT_TAP_MAX_SCALE_DELTA))

                    if (interaction == InteractionMode.TRANSFORM) {
                        // Pas d'annuler / rétablir pendant une transformation : le tape annule la transformation.
                        lastQuickPinchEndMs = -1.0
                        if (isTap && maxPointersInGesture >= 2) listener.onTransformCancelRequest()
                    } else if (isTap && maxPointersInGesture == 2) {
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
                        if (allowQuickPinchReset &&
                            lastQuickPinchEndMs >= 0.0 &&
                            (tMs - lastQuickPinchEndMs) <= doublePinchWindowMs
                        ) {
                            lastQuickPinchEndMs = -1.0
                            listener.onResetView()
                            gestureEventObserver?.invoke(GestureEvent.ViewReset)
                        } else {
                            lastQuickPinchEndMs = if (allowQuickPinchReset) tMs else -1.0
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

    private fun spreadsInPlace(x: Float, y: Float, touchMajorPx: Float): Boolean {
        if (hypot(x - downX, y - downY) > longPressSlopPx * PALM_STILLNESS_FRACTION) fingerMovedFromDown = true
        return !fingerMovedFromDown && initialTouchMajorPx > 0f &&
            touchMajorPx >= palmTouchMajorPx * PALM_GROWN_THRESHOLD_FRACTION &&
            touchMajorPx >= initialTouchMajorPx * PALM_GROWTH_RATIO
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
        // Cause du bug « la pipette ne se déclenche jamais » : tolérance de 20 px mesurée depuis le point de pose brut,
        // alors que le centre du doigt glisse de plusieurs dizaines de px à l'écrasement et que le désarmement était définitif.
        const val DEFAULT_LONG_PRESS_SLOP_PX = 36f
        const val DEFAULT_LONG_PRESS_SETTLE_MS = 120.0
        const val DEFAULT_QUICKSHAPE_HOLD_MS = EsquisseConstants.QUICKSHAPE_HOLD_MS.toDouble()
        const val MIN_PALM_THRESHOLD_MM = 10.0f
        const val MAX_PALM_THRESHOLD_MM = 30.0f
        const val DEFAULT_PALM_THRESHOLD_MM = 18.0f
        const val DEFAULT_PALM_TOUCH_MAJOR_PX = 180f
        private const val PALM_STILLNESS_FRACTION = 0.5f
        private const val PALM_GROWN_THRESHOLD_FRACTION = 0.85f
        private const val PALM_GROWTH_RATIO = 1.5f

        /** Convertit un diamètre physique en millimètres vers des pixels d'écran. */
        fun mmToPx(mm: Float, xdpi: Float): Float {
            val safeDpi = if (xdpi.isFinite() && xdpi > 0f) xdpi else 160f
            return mm.coerceAtLeast(0.5f) * (safeDpi / 25.4f)
        }
    }
}
