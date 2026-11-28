package fr.esquisse.app.canvas

import android.content.Context
import android.opengl.GLSurfaceView
import android.view.MotionEvent
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.atan2
import kotlin.math.hypot

/**
 * Surface OpenGL ES 2.0 gérant le tracé 1 doigt/stylet (avec rejet de point
 * parasite sur geste 2 doigts) et les gestes multitouch (zoom/pan/rotation,
 * tap 2 doigts = Annuler, tap 3 doigts = Rétablir).
 */
class DrawingSurfaceView(
    context: Context,
    private val onHistoryChanged: (canUndo: Boolean, canRedo: Boolean) -> Unit,
) : GLSurfaceView(context) {

    private val bridge = NativeCanvasBridge(1920, 1200)

    var brushColorArgb: Int = 0xFF1E1E1E.toInt()
    var brushRadiusPx: Float = 16f
    var brushOpacity: Float = 0.95f
    var brushType: Int = 0 // 0=Crayon, 1=Plume, 2=Pinceau, 3=Gomme

    private var panX = 0f
    private var panY = 0f
    private var zoom = 1f
    private var rotationRad = 0f
    private var initialZoomComputed = false

    private enum class GestureMode { IDLE, STROKE, MULTITOUCH }

    private var mode = GestureMode.IDLE
    private var strokeStartMs = 0L

    // Suivi multitouch (zoom/pan/rotation + tap 2/3 doigts)
    private var maxPointersInGesture = 0
    private var gestureDownMs = 0L
    private var totalMoveDist = 0f
    private var prevMidX = 0f
    private var prevMidY = 0f
    private var prevSpan = 0f
    private var prevAngle = 0f

    init {
        setEGLContextClientVersion(2)
        setRenderer(object : Renderer {
            override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
                bridge.onSurfaceCreated()
            }

            override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
                bridge.onSurfaceChanged(width, height)
                if (!initialZoomComputed && width > 0 && height > 0) {
                    val zx = width * 0.92f / 1920f
                    val zy = height * 0.92f / 1200f
                    zoom = minOf(zx, zy)
                    initialZoomComputed = true
                }
            }

            override fun onDrawFrame(gl: GL10?) {
                bridge.onDrawFrame()
            }
        })
        renderMode = RENDERMODE_WHEN_DIRTY
    }

    fun undo() {
        queueEvent {
            if (bridge.undo()) {
                post { fr.esquisse.app.ui.HapticFeedback.confirmGesture(this) }
                requestRender()
                notifyHistory()
            }
        }
    }

    fun redo() {
        queueEvent {
            if (bridge.redo()) {
                post { fr.esquisse.app.ui.HapticFeedback.confirmGesture(this) }
                requestRender()
                notifyHistory()
            }
        }
    }

    fun release() {
        queueEvent { bridge.destroy() }
    }

    private fun notifyHistory() {
        val u = bridge.canUndo()
        val r = bridge.canRedo()
        post { onHistoryChanged(u, r) }
    }

    private fun resolveHardwarePressure(event: MotionEvent, pointerIdx: Int): Float {
        val toolType = event.getToolType(pointerIdx)
        if (toolType == MotionEvent.TOOL_TYPE_STYLUS || toolType == MotionEvent.TOOL_TYPE_ERASER) {
            val range = event.device?.getMotionRange(MotionEvent.AXIS_PRESSURE)
            if (range != null && range.range > 0f) {
                val norm = (event.getPressure(pointerIdx) - range.min) / range.range
                return norm.coerceIn(0.08f, 1.0f)
            }
        }
        // -1f signale au moteur C++ d'utiliser la dynamique vitesse + temps de pause + taper
        return -1.0f
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                mode = GestureMode.STROKE
                strokeStartMs = event.eventTime
                maxPointersInGesture = 1
                gestureDownMs = event.eventTime
                totalMoveDist = 0f

                val x = event.x
                val y = event.y

                val rgba = brushColorArgb
                val rad = brushRadiusPx
                val op = brushOpacity
                val activeType = if (event.getToolType(0) == MotionEvent.TOOL_TYPE_ERASER) 3 else brushType
                val pressure = resolveHardwarePressure(event, 0)

                queueEvent {
                    bridge.beginStroke(x, y, event.eventTime.toDouble(), pressure, rgba, rad, op, activeType)
                    requestRender()
                }
            }

            MotionEvent.ACTION_POINTER_DOWN -> {
                maxPointersInGesture = maxOf(maxPointersInGesture, event.pointerCount)
                if (mode == GestureMode.STROKE) {
                    if (event.eventTime - strokeStartMs <= 90L) {
                        queueEvent {
                            bridge.cancelStroke()
                            requestRender()
                        }
                    } else {
                        queueEvent {
                            bridge.endStroke()
                            requestRender()
                            notifyHistory()
                        }
                    }
                    mode = GestureMode.MULTITOUCH
                }
                if (event.pointerCount == 2) {
                    updateTwoFingerBaseline(event)
                }
            }

            MotionEvent.ACTION_POINTER_UP -> {
                // Réaligner la baseline quand un doigt se lève pour ne pas gonfler totalMoveDist
                val remaining = event.pointerCount - 1
                if (remaining == 2) {
                    val upIdx = event.actionIndex
                    val idx = IntArray(2)
                    var k = 0
                    for (i in 0 until event.pointerCount) {
                        if (i != upIdx && k < 2) {
                            idx[k++] = i
                        }
                    }
                    val x0 = event.getX(idx[0])
                    val y0 = event.getY(idx[0])
                    val x1 = event.getX(idx[1])
                    val y1 = event.getY(idx[1])
                    prevMidX = (x0 + x1) * 0.5f
                    prevMidY = (y0 + y1) * 0.5f
                    prevSpan = hypot(x1 - x0, y1 - y0).coerceAtLeast(1f)
                    prevAngle = atan2(y1 - y0, x1 - x0)
                }
            }

            MotionEvent.ACTION_MOVE -> {
                if (mode == GestureMode.STROKE && event.pointerCount == 1) {
                    val histSize = event.historySize
                    for (h in 0 until histSize) {
                        val hx = event.getHistoricalX(0, h)
                        val hy = event.getHistoricalY(0, h)
                        val ht = event.getHistoricalEventTime(h)
                        val hp = resolveHardwarePressure(event, 0)
                        queueEvent { bridge.moveStroke(hx, hy, ht.toDouble(), hp) }
                    }
                    val x = event.x
                    val y = event.y
                    val p = resolveHardwarePressure(event, 0)
                    queueEvent {
                        bridge.moveStroke(x, y, event.eventTime.toDouble(), p)
                        requestRender()
                    }
                } else if (mode == GestureMode.MULTITOUCH && event.pointerCount == 2 && maxPointersInGesture == 2) {
                    val x0 = event.getX(0)
                    val y0 = event.getY(0)
                    val x1 = event.getX(1)
                    val y1 = event.getY(1)
                    val midX = (x0 + x1) * 0.5f
                    val midY = (y0 + y1) * 0.5f
                    val span = hypot(x1 - x0, y1 - y0).coerceAtLeast(1f)
                    val angle = atan2(y1 - y0, x1 - x0)

                    val dx = midX - prevMidX
                    val dy = midY - prevMidY
                    totalMoveDist += hypot(dx, dy)

                    panX += dx
                    panY += dy
                    zoom = (zoom * (span / prevSpan)).coerceIn(0.15f, 12.0f)

                    var dAngle = angle - prevAngle
                    if (dAngle > Math.PI) dAngle -= (2.0 * Math.PI).toFloat()
                    if (dAngle < -Math.PI) dAngle += (2.0 * Math.PI).toFloat()
                    rotationRad += dAngle

                    prevMidX = midX
                    prevMidY = midY
                    prevSpan = span
                    prevAngle = angle

                    val px = panX
                    val py = panY
                    val z = zoom
                    val rot = rotationRad
                    queueEvent {
                        bridge.setCamera(px, py, z, rot)
                        requestRender()
                    }
                }
            }

            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                if (mode == GestureMode.STROKE) {
                    queueEvent {
                        if (event.actionMasked == MotionEvent.ACTION_CANCEL) {
                            bridge.cancelStroke()
                        } else {
                            bridge.endStroke()
                        }
                        requestRender()
                        notifyHistory()
                    }
                } else if (mode == GestureMode.MULTITOUCH && event.actionMasked == MotionEvent.ACTION_UP) {
                    val duration = event.eventTime - gestureDownMs
                    if (duration <= 380L && (maxPointersInGesture >= 3 || totalMoveDist < 40f)) {
                        if (maxPointersInGesture == 2) {
                            undo()
                        } else if (maxPointersInGesture >= 3) {
                            redo()
                        }
                    }
                }
                mode = GestureMode.IDLE
            }
        }
        return true
    }

    private fun updateTwoFingerBaseline(event: MotionEvent) {
        val x0 = event.getX(0)
        val y0 = event.getY(0)
        val x1 = event.getX(1)
        val y1 = event.getY(1)
        prevMidX = (x0 + x1) * 0.5f
        prevMidY = (y0 + y1) * 0.5f
        prevSpan = hypot(x1 - x0, y1 - y0).coerceAtLeast(1f)
        prevAngle = atan2(y1 - y0, x1 - x0)
    }
}
