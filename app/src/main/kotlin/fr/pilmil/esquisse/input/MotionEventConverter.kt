package fr.pilmil.esquisse.input

import android.os.Build
import android.view.MotionEvent
import fr.pilmil.esquisse.engine.RawSampleBuffer

/**
 * Convertisseur unique de [MotionEvent] Android vers tableaux primitifs et entrées de [GestureArbiter].
 * Toute lecture d'axes Android (historiques, pression stylet, touchMajor, inclinaison, orientation)
 * est isolée dans ce fichier.
 */
object MotionEventConverter {

    fun isCanceled(flags: Int): Boolean = (flags and MotionEvent.FLAG_CANCELED) != 0

    fun toTouchAction(
        event: MotionEvent,
        activePointerId: Int = MotionEvent.INVALID_POINTER_ID,
    ): TouchAction? {
        val isActivePointer = event.actionMasked != MotionEvent.ACTION_POINTER_UP ||
            activePointerId == MotionEvent.INVALID_POINTER_ID ||
            event.getPointerId(event.actionIndex) == activePointerId
        return toTouchAction(event.actionMasked, event.flags, isActivePointer)
    }

    fun toTouchAction(
        actionMasked: Int,
        flags: Int = 0,
        isActivePointer: Boolean = true,
    ): TouchAction? = when (actionMasked) {
        MotionEvent.ACTION_DOWN -> TouchAction.DOWN
        MotionEvent.ACTION_POINTER_DOWN -> TouchAction.POINTER_DOWN
        MotionEvent.ACTION_MOVE -> TouchAction.MOVE
        MotionEvent.ACTION_POINTER_UP -> if (isActivePointer && isCanceled(flags)) {
            TouchAction.CANCEL
        } else {
            TouchAction.POINTER_UP
        }
        MotionEvent.ACTION_UP -> if (isCanceled(flags)) TouchAction.CANCEL else TouchAction.UP
        MotionEvent.ACTION_CANCEL -> TouchAction.CANCEL
        else -> null
    }

    fun toPointerTool(event: MotionEvent, pointerIndex: Int = 0): PointerTool {
        if (pointerIndex !in 0 until event.pointerCount) return PointerTool.UNKNOWN
        return when (event.getToolType(pointerIndex)) {
            MotionEvent.TOOL_TYPE_FINGER -> PointerTool.FINGER
            MotionEvent.TOOL_TYPE_STYLUS -> PointerTool.STYLUS
            MotionEvent.TOOL_TYPE_ERASER -> PointerTool.ERASER
            // Souris, événements injectés (adb, accessibilité) et dalles qui ne renseignent pas l'outil :
            // on dessine comme au doigt plutôt que d'ignorer le geste.
            else -> PointerTool.FINGER
        }
    }

    /**
     * Pression normalisée dans `[0, 1]` pour un stylet via `getMotionRange(AXIS_PRESSURE)`,
     * ou `< 0` pour un tracé au doigt / sans capteur de pression.
     * [curve] (réglage utilisateur) ne s'applique qu'à la pression stylet, jamais au doigt (`-1`).
     */
    fun normalizePressure(
        event: MotionEvent,
        pointerIndex: Int,
        rawPressure: Float,
        curve: PressureCurve = PressureCurve.LINEAR,
    ): Float {
        if (pointerIndex !in 0 until event.pointerCount) return -1f
        val toolType = event.getToolType(pointerIndex)
        if (toolType != MotionEvent.TOOL_TYPE_STYLUS && toolType != MotionEvent.TOOL_TYPE_ERASER) {
            return -1f
        }
        val device = event.device ?: return -1f
        val range = device.getMotionRange(MotionEvent.AXIS_PRESSURE, event.source)
            ?: device.getMotionRange(MotionEvent.AXIS_PRESSURE)
            ?: return -1f
        if (range.range <= 0f || !rawPressure.isFinite()) return -1f
        return curve.apply((rawPressure - range.min) / range.range)
    }

    fun sanitizeTouchMajor(rawTouchMajor: Float): Float =
        if (rawTouchMajor.isFinite() && rawTouchMajor > 0f) rawTouchMajor else -1f

    fun sanitizeAngle(raw: Float): Float = if (raw.isFinite()) raw else 0f

    fun isStylusPrimaryButtonPressed(event: MotionEvent): Boolean =
        (event.buttonState and MotionEvent.BUTTON_STYLUS_PRIMARY) != 0

    /** Horodatage en millisecondes avec résolution nanoseconde sur API 34+. */
    fun eventTimeMs(event: MotionEvent): Double =
        if (Build.VERSION.SDK_INT >= 34) {
            event.eventTimeNanos / 1_000_000.0
        } else {
            event.eventTime.toDouble()
        }

    /** Horodatage historique en millisecondes avec résolution nanoseconde sur API 34+. */
    fun historicalEventTimeMs(event: MotionEvent, pos: Int): Double =
        if (Build.VERSION.SDK_INT >= 34) {
            event.getHistoricalEventTimeNanos(pos) / 1_000_000.0
        } else {
            event.getHistoricalEventTime(pos).toDouble()
        }

    /**
     * Remplit [outBuffer] avec tous les points historiques puis le point courant du pointeur 0,
     * sans aucune allocation par événement.
     */
    fun extractSamplesInto(
        event: MotionEvent,
        outBuffer: RawSampleBuffer,
        pointerIndex: Int = 0,
        curve: PressureCurve = PressureCurve.LINEAR,
    ) {
        outBuffer.clear()
        if (pointerIndex !in 0 until event.pointerCount) return

        val histCount = event.historySize
        for (h in 0 until histCount) {
            val sx = event.getHistoricalX(pointerIndex, h)
            val sy = event.getHistoricalY(pointerIndex, h)
            val tMs = historicalEventTimeMs(event, h)
            val p = normalizePressure(event, pointerIndex, event.getHistoricalPressure(pointerIndex, h), curve)
            val tm = sanitizeTouchMajor(event.getHistoricalTouchMajor(pointerIndex, h))
            val tilt = sanitizeAngle(event.getHistoricalAxisValue(MotionEvent.AXIS_TILT, pointerIndex, h))
            val ori = sanitizeAngle(event.getHistoricalOrientation(pointerIndex, h))
            outBuffer.add(sx, sy, tMs, p, tm, tilt, ori)
        }

        val sx = event.getX(pointerIndex)
        val sy = event.getY(pointerIndex)
        val tMs = eventTimeMs(event)
        val p = normalizePressure(event, pointerIndex, event.getPressure(pointerIndex), curve)
        val tm = sanitizeTouchMajor(event.getTouchMajor(pointerIndex))
        val tilt = sanitizeAngle(event.getAxisValue(MotionEvent.AXIS_TILT, pointerIndex))
        val ori = sanitizeAngle(event.getOrientation(pointerIndex))
        outBuffer.add(sx, sy, tMs, p, tm, tilt, ori)
    }

    /**
     * Extrait les deux pointeurs utiles pour [GestureArbiter] (y compris lors d'un `ACTION_POINTER_UP`
     * quand 3 doigts retombent à 2 doigts).
     */
    fun resolveTwoPointers(
        event: MotionEvent,
        action: TouchAction,
        outCoords: FloatArray,
    ) {
        val count = event.pointerCount
        if (count <= 0) return

        if (action == TouchAction.POINTER_UP && count >= 3) {
            val upIdx = event.actionIndex
            var slot = 0
            for (i in 0 until count) {
                if (i == upIdx) continue
                if (slot == 0) {
                    outCoords[0] = event.getX(i)
                    outCoords[1] = event.getY(i)
                } else {
                    outCoords[2] = event.getX(i)
                    outCoords[3] = event.getY(i)
                    break
                }
                slot++
            }
            return
        }

        outCoords[0] = event.getX(0)
        outCoords[1] = event.getY(0)
        if (count >= 2) {
            outCoords[2] = event.getX(1)
            outCoords[3] = event.getY(1)
        } else {
            outCoords[2] = 0f
            outCoords[3] = 0f
        }
    }
}
