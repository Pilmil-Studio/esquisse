package fr.pilmil.esquisse.atelier

import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.canvas.SelectionTouchHost
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.input.InteractionMode
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.math.cos
import kotlin.math.sin

enum class SelectionShape { LASSO, RECT, ELLIPSE, WAND }

/**
 * Miroir du contenu en transformation autour du centre du cadre, l'axe restant vertical ([vertical] = faux) ou
 * horizontal ([vertical] = vrai) **à l'écran**, quelle que soit la rotation [viewRotationRad] de la vue.
 *
 * En toile, le miroir d'axe vertical à l'écran est le miroir d'axe vertical de la toile suivi d'une rotation de
 * −2 × l'angle de la vue (sans cette rotation, une vue tournée de 90° retournait le contenu dans l'autre sens).
 * Le miroir de vue (symétrie gauche-droite de l'affichage) ne change rien : il commute avec ce miroir.
 */
internal fun TransformGesture.mirrorOnScreen(vertical: Boolean, viewRotationRad: Float) {
    if (vertical) mirrorVertical() else mirrorHorizontal()
    val twist = -2.0 * viewRotationRad
    if (twist != 0.0) pinch(centerX, centerY, centerX, centerY, 1.0, twist)
}

/** Contour du lasso en cours de tracé, en coordonnées de toile ; [version] fait redessiner l'aperçu. */
class LassoTrace {
    private var xy = FloatArray(512)

    var count = 0
        private set

    var version by mutableIntStateOf(0)
        private set

    fun clear() {
        count = 0
        version++
    }

    fun add(x: Float, y: Float) {
        if (count * 2 + 2 > xy.size) xy = xy.copyOf(xy.size * 2)
        xy[count * 2] = x
        xy[count * 2 + 1] = y
        count++
        version++
    }

    fun x(i: Int): Float = xy[i * 2]
    fun y(i: Int): Float = xy[i * 2 + 1]
    fun snapshot(): FloatArray = xy.copyOf(count * 2)
}

/**
 * Sélection et transformation côté appli (partie B de `specs/evolutions/01-selection-lasso.md`) : garde le
 * [SelectionModel], les gestes en cours, et appelle le moteur sur son thread (`runOnEngine`). Le modèle n'est mis à jour
 * qu'après un code ES_OK du moteur, pour refléter exactement ce qu'il a reçu.
 *
 * Sortie de l'Atelier, changement de feuillet, mise en arrière-plan pendant une transformation : [commitIfTransforming]
 * valide. C'est le choix le moins destructeur, rien ne se perd.
 */
class SelectionController(
    private val view: EsquisseCanvasView,
    private val context: Context,
    private val atelier: AtelierController,
) : SelectionTouchHost {
    val model = SelectionModel()

    /** Incrémenté à chaque changement du modèle (les polygones ne sont pas un état Compose). */
    var modelVersion by mutableIntStateOf(0)
        private set

    /** Mode « Sélection » : le doigt entoure une zone au lieu de dessiner. */
    var active by mutableStateOf(false)
        private set

    var mode by mutableStateOf(SelectionMode.NEW)
        private set

    var shape by mutableStateOf(SelectionShape.LASSO)
        private set

    var autoAction by mutableStateOf(SelectionAutoAction.SELECT)
        private set

    var featherPx by mutableFloatStateOf(0f)
        private set

    var wandTolerance by mutableFloatStateOf(0.15f)
        private set

    private var shapeStartX = 0f
    private var shapeStartY = 0f

    // Ellipse ou rectangle : garder le doigt immobile ~0,5 s contraint la forme en cercle ou en carré (retour d'essai).
    private var shapeLastX = 0f
    private var shapeLastY = 0f
    private var holdAnchorX = 0f
    private var holdAnchorY = 0f

    /** Vrai quand l'ellipse est devenue un cercle (ou le rectangle un carré) après un appui immobile. */
    var shapeConstrained by mutableStateOf(false)
        private set

    /** Retour haptique et visuel quand l'appui immobile contraint la forme. */
    var onShapeConstrained: () -> Unit = {}

    private val holdToConstrain = Runnable {
        if (shape == SelectionShape.ELLIPSE || shape == SelectionShape.RECT) {
            if (!shapeConstrained) {
                shapeConstrained = true
                onShapeConstrained()
            }
            updateShapeTrace(shapeLastX, shapeLastY)
        }
    }

    val lasso = LassoTrace()

    /** Non nul pendant une transformation (le contenu est soulevé dans le moteur). */
    var transform by mutableStateOf<TransformGesture?>(null)
        private set

    /** Mode déformation par grille 3×3 (9 poignées) au lieu de la transformation affine. */
    var meshMode by mutableStateOf(false)
        private set

    /** Mode distorsion libre 4 coins (sous-mode de meshMode manipulant uniquement les 4 coins). */
    var quadMode by mutableStateOf(false)
        private set

    val meshPoints = FloatArray(18)
    private var activeMeshHandle = -1
    private val glMesh = FloatArray(18)

    /** Incrémenté à chaque changement des paramètres de [transform]. */
    var transformVersion by mutableIntStateOf(0)
        private set

    val transforming: Boolean get() = transform != null

    /** Message court affiché par l'écran (toast). */
    var onMessage: (String) -> Unit = {}

    /** Retour haptique quand la mise à l'échelle libre s'active. */
    var onFreeScale: () -> Unit = {}

    private val density = context.resources.displayMetrics.density.coerceAtLeast(1f)
    private var beginPending = false

    private val matrix = FloatArray(6)
    private val glMatrix = FloatArray(6)
    private val updatePending = AtomicBoolean(false)
    private var sendMesh = false
    private val updateLock = Any()

    @Volatile
    private var updateRequestNs = 0L

    private fun str(id: Int) = context.getString(id)

    // ---- Entrée et sortie du mode ----

    fun enter() {
        if (active) return
        active = true
        updateMode()
    }

    /** « Terminer » : retour à l'outil de dessin ; la sélection du moteur reste en place. */
    fun finish() {
        commitIfTransforming()
        active = false
        lasso.clear()
        updateMode()
    }

    private fun updateMode() {
        view.interactionMode = when {
            transform != null || beginPending -> InteractionMode.TRANSFORM
            active -> InteractionMode.SELECT
            else -> InteractionMode.DRAW
        }
    }

    fun cycleMode() {
        mode = mode.next()
        model.mode = mode
    }

    fun toggleAutoAction(target: SelectionAutoAction) {
        autoAction = autoAction.toggle(target)
    }

    private fun bump() {
        modelVersion++
    }

    private fun locked(): Boolean =
        atelier.layers.firstOrNull { it.id == atelier.activeLayerId }?.alphaLock == true

    private fun idle(): Boolean = active && transform == null && !beginPending

    /** Sélection modifiable : hors transformation (le moteur refuse tout pendant une transformation). */
    private fun editable(): Boolean = transform == null && !beginPending

    // ---- Modifier la sélection ----

    private fun selectionOp(engineOp: (fr.pilmil.esquisse.engine.EsquisseEngine) -> Int, onOk: () -> Unit) {
        if (!editable()) return
        view.runOnEngine { e ->
            val rc = engineOp(e)
            view.post {
                if (rc >= 0) {
                    onOk()
                    bump()
                } else {
                    reportSelection(rc)
                }
            }
        }
    }

    fun selectAll() = selectionOp({ it.selectionAll() }) { model.selectAll() }
    fun invert() = selectionOp({ it.selectionInvert() }) { model.invert() }
    fun clear() = selectionOp({ it.selectionClear() }) { model.clear() }

    /** Croix du badge « Dans la sélection » : désélectionner depuis l'outil de dessin. */
    fun deselect() = clear()

    private fun applyLasso(xy: FloatArray) {
        if (!idle()) return
        val action = autoAction
        if (action == SelectionAutoAction.SELECT) {
            val m = mode
            selectionOp({ it.selectionLasso(xy, xy.size / 2, m.engineCode) }) { model.applyLasso(xy, m.engineCode) }
            return
        }
        when (action.layerBlock(atelier.activeLayerLocked, locked())) {
            SelectionLayerBlock.LAYER_LOCKED -> return onMessage(str(R.string.fb_layer_is_locked))
            SelectionLayerBlock.ALPHA_LOCKED -> return onMessage(str(R.string.sel_msg_locked))
            null -> Unit
        }
        val color = view.brushColorArgb
        view.runOnEngine(redraw = true) { e ->
            val lassoRc = e.selectionLasso(xy, xy.size / 2, EsquisseConstants.SELECTION_REPLACE)
            if (lassoRc < 0) {
                view.post { reportSelection(lassoRc) }
                return@runOnEngine
            }
            val rc = when (action) {
                SelectionAutoAction.FILL -> e.fillGradient(0f, 0f, 1f, 0f, color, color, 0)
                SelectionAutoAction.ERASE -> e.selectionErase()
                SelectionAutoAction.SELECT -> EsquisseConstants.ES_OK
            }
            e.selectionClear()
            view.post {
                model.clear()
                bump()
                if (rc >= 0) afterOperation() else reportOp(rc)
            }
        }
    }

    private fun reportSelection(rc: Int) {
        if (rc == EsquisseConstants.ES_ERR_STATE) onMessage(str(R.string.sel_msg_too_complex)) else onMessage(str(R.string.msg_action_failed))
    }

    private fun reportOp(rc: Int) {
        when {
            rc >= 0 -> Unit
            rc == EsquisseConstants.ES_ERR_STATE ->
                onMessage(str(if (locked()) R.string.sel_msg_locked else R.string.sel_msg_empty))
            else -> onMessage(str(R.string.msg_action_failed))
        }
    }

    /** Miniatures, liste des calques et état annuler / rétablir : comme après un remplissage ou une importation. */
    private fun afterOperation() {
        view.notifyHistoryExtended()
        atelier.refreshLayers()
    }

    // ---- Effacer, copier, couper ----

    fun createLayerMask() {
        if (idle() && !model.whole && !locked()) atelier.setLayerMask(atelier.activeLayerId, fromSelection = true)
    }

    fun erase() {
        if (!idle()) return
        if (model.whole) return onMessage(str(R.string.sel_msg_empty))
        if (locked()) return onMessage(str(R.string.sel_msg_locked))
        view.runOnEngine(redraw = true) { e ->
            val rc = e.selectionErase()
            view.post { if (rc >= 0) afterOperation() else reportOp(rc) }
        }
    }

    /** Copie ([cut] = false) ou coupe la sélection vers un nouveau calque ; le calque actif ne change pas. */
    fun toNewLayer(cut: Boolean) {
        if (!idle()) return
        if (cut && model.whole) return onMessage(str(R.string.sel_msg_empty))
        if (cut && locked()) return onMessage(str(R.string.sel_msg_locked))
        view.runOnEngine(redraw = true) { e ->
            val rc = e.selectionToNewLayer(cut)
            view.post {
                if (rc >= 0) {
                    afterOperation()
                    onMessage(str(if (cut) R.string.sel_msg_cut else R.string.sel_msg_copied))
                } else {
                    reportOp(rc)
                }
            }
        }
    }

    // ---- Transformation ----

    fun beginTransform() {
        if (!idle()) return
        if (locked()) return onMessage(str(R.string.sel_msg_locked))
        beginPending = true
        updateMode()
        view.runOnEngine { e ->
            val rc = e.transformBegin()
            val bounds = FloatArray(4)
            val hasBounds = rc == EsquisseConstants.ES_OK && e.selectionBounds(bounds)
            val w = e.canvasWidth.toFloat()
            val h = e.canvasHeight.toFloat()
            view.post {
                beginPending = false
                if (rc != EsquisseConstants.ES_OK) {
                    reportOp(rc)
                } else {
                    // Sans sélection : tout le calque.
                    val frame = if (hasBounds) bounds else floatArrayOf(0f, 0f, w, h)
                    val g = TransformGesture.fromBounds(frame)
                    if (g == null) {
                        view.runOnEngine { it.transformCancel() }
                    } else {
                        transform = g
                        transformVersion++
                    }
                }
                updateMode()
            }
        }
    }

    /** Valide : le moteur calcule le résultat (1 étape d'historique). */
    fun commitTransform() {
        val g = transform ?: return
        val wasMesh = meshMode
        val pts = if (wasMesh) synchronized(meshPoints) { meshPoints.copyOf() } else null
        val m = FloatArray(6)
        if (!wasMesh) g.writeMatrix(m)
        transform = null
        meshMode = false
        quadMode = false
        activeMeshHandle = -1
        updateMode()
        // La sélection suit le contenu : ses polygones passent par la matrice validée (absence de sélection : inchangée).
        val moved = if (!wasMesh && !g.isIdentity) model.transformedSnapshot(m) else null
        view.runOnEngine(redraw = true) { e ->
            val updated = if (pts != null) e.transformUpdateMesh(pts) else e.transformUpdate(m)
            val rc = if (updated >= 0) e.transformCommit() else updated
            if (rc < 0 && e.transformActive()) e.transformCancel()
            val followed = moved != null && rc >= 0 && rebuildSelection(e, moved)
            if ((moved != null && rc >= 0 && !followed) || (wasMesh && rc >= 0)) e.selectionClear()
            view.post {
                if (rc >= 0) {
                    if (moved != null) {
                        if (followed) model.restore(moved) else model.clear()
                        bump()
                    } else if (wasMesh) {
                        model.clear()
                        bump()
                    }
                    afterOperation()
                } else {
                    reportOp(rc)
                }
            }
        }
    }

    /**
     * Renvoie au moteur la sélection transformée : désélectionner, partir d'une sélection vide (inverser une absence de
     * sélection), ajouter ou retirer chaque polygone dans l'ordre, puis inverser si besoin. Faux au premier refus.
     */
    private fun rebuildSelection(e: fr.pilmil.esquisse.engine.EsquisseEngine, snap: SelectionModel.Snapshot): Boolean {
        if (e.selectionClear() < 0 || e.selectionInvert() < 0) return false
        for (p in snap.polygons) {
            val mode = if (p.subtract) EsquisseConstants.SELECTION_SUBTRACT else EsquisseConstants.SELECTION_ADD
            if (e.selectionLasso(p.xy, p.pointCount, mode) < 0) return false
        }
        if (snap.inverted && e.selectionInvert() < 0) return false
        return true
    }

    fun cancelTransform() {
        if (transform == null) return
        transform = null
        meshMode = false
        quadMode = false
        activeMeshHandle = -1
        updateMode()
        view.runOnEngine(redraw = true) { it.transformCancel() }
    }

    fun toggleMeshMode() {
        val g = transform ?: return
        if (!meshMode || quadMode) {
            if (!meshMode) synchronized(meshPoints) { g.writeMesh3x3(meshPoints) }
            meshMode = true
            quadMode = false
            activeMeshHandle = -1
            pushMeshUpdate()
        } else {
            meshMode = false
            quadMode = false
            activeMeshHandle = -1
            pushUpdate()
        }
    }

    fun toggleQuadMode() {
        val g = transform ?: return
        if (!meshMode || !quadMode) {
            if (!meshMode) synchronized(meshPoints) { g.writeMesh3x3(meshPoints) }
            meshMode = true
            quadMode = true
            activeMeshHandle = -1
            interpolateQuadInnerPoints()
            pushMeshUpdate()
        } else {
            meshMode = false
            quadMode = false
            activeMeshHandle = -1
            pushUpdate()
        }
    }

    private fun interpolateQuadInnerPoints() {
        synchronized(meshPoints) {
            fun lerp(a: Int, b: Int, dst: Int) {
                meshPoints[2 * dst] = (meshPoints[2 * a] + meshPoints[2 * b]) * 0.5f
                meshPoints[2 * dst + 1] = (meshPoints[2 * a + 1] + meshPoints[2 * b + 1]) * 0.5f
            }
            lerp(0, 2, 1) // haut milieu
            lerp(6, 8, 7) // bas milieu
            lerp(0, 6, 3) // gauche milieu
            lerp(2, 8, 5) // droite milieu
            lerp(1, 7, 4) // centre
        }
    }

    /** Sortie de l'écran, changement de feuillet ou arrière-plan : on valide plutôt que de perdre le travail. */
    fun commitIfTransforming() {
        if (transform != null) commitTransform()
    }

    fun mirrorHorizontal() = flipOnScreen(vertical = false)

    fun mirrorVertical() = flipOnScreen(vertical = true)

    /** Miroir « à l'écran » : l'axe suit l'écran, pas la toile, donc la rotation de la vue compte. */
    private fun flipOnScreen(vertical: Boolean) {
        if (meshMode) return
        val g = transform ?: return
        g.mirrorOnScreen(vertical, view.currentTransform.rotationRad)
        pushUpdate()
    }

    private fun pushMeshUpdate() {
        synchronized(updateLock) { sendMesh = true }
        schedulePreviewUpdate()
    }

    private fun pushUpdate() {
        val g = transform ?: return
        synchronized(updateLock) {
            g.writeMatrix(matrix)
            sendMesh = false
        }
        schedulePreviewUpdate()
    }

    /** Une seule mise à jour en attente. Le mode et les coordonnées les plus récents partent ensemble. */
    private fun schedulePreviewUpdate() {
        transformVersion++
        val now = System.nanoTime()
        // Un rappel perdu quand le rendu n'était pas prêt ne doit pas bloquer les mises à jour suivantes.
        if (updatePending.compareAndSet(false, true) || now - updateRequestNs > STALE_NS) {
            updateRequestNs = now
            view.runOnEngine(redraw = true) { e ->
                updatePending.set(false)
                val mesh = synchronized(updateLock) {
                    if (sendMesh) {
                        synchronized(meshPoints) { System.arraycopy(meshPoints, 0, glMesh, 0, 18) }
                    } else {
                        System.arraycopy(matrix, 0, glMatrix, 0, 6)
                    }
                    sendMesh
                }
                if (mesh) e.transformUpdateMesh(glMesh) else e.transformUpdate(glMatrix)
            }
        }
    }

    // ---- Gestes (SelectionTouchHost) ----

    fun cycleShape() {
        shape = SelectionShape.entries[(shape.ordinal + 1) % SelectionShape.entries.size]
    }

    fun setSelectionFeather(radiusPx: Float) {
        featherPx = radiusPx.coerceIn(0f, 32f)
        view.runOnEngine(redraw = true) { e ->
            e.selectionFeather(featherPx)
        }
    }

    /** Dilate (positif) ou contracte (négatif) la sélection de [deltaPx] pixels de toile. */
    fun expandSelection(deltaPx: Float) {
        view.runOnEngine(redraw = true) { e ->
            e.selectionExpand(deltaPx)
        }
    }

    override fun lassoBegin(cx: Float, cy: Float) {
        shapeStartX = cx
        shapeStartY = cy
        shapeLastX = cx
        shapeLastY = cy
        holdAnchorX = cx
        holdAnchorY = cy
        shapeConstrained = false
        view.removeCallbacks(holdToConstrain)
        lasso.clear()
        if (shape != SelectionShape.WAND) {
            lasso.add(cx, cy)
        }
    }

    override fun lassoMove(cx: Float, cy: Float) {
        shapeLastX = cx
        shapeLastY = cy
        if (shape == SelectionShape.ELLIPSE || shape == SelectionShape.RECT) {
            // Tout déplacement visible relance l'attente : seul un doigt immobile contraint la forme.
            val tolerance = HOLD_TOLERANCE_DP * density / view.currentTransform.zoom.coerceAtLeast(0.01f)
            if (kotlin.math.hypot(cx - holdAnchorX, cy - holdAnchorY) > tolerance) {
                holdAnchorX = cx
                holdAnchorY = cy
                view.removeCallbacks(holdToConstrain)
                view.postDelayed(holdToConstrain, HOLD_TO_CONSTRAIN_MS)
            }
        }
        updateShapeTrace(cx, cy)
    }

    private fun updateShapeTrace(cx: Float, cy: Float) {
        when (shape) {
            SelectionShape.LASSO -> {
                val n = lasso.count
                if (n > 0) {
                    val minD = LASSO_MIN_STEP_PX / view.currentTransform.zoom
                    if (!SelectionModel.isFarEnough(lasso.x(n - 1), lasso.y(n - 1), cx, cy, minD)) return
                }
                lasso.add(cx, cy)
            }
            SelectionShape.RECT -> {
                val (ex, ey) = constrainedCorner(cx, cy)
                lasso.clear()
                lasso.add(shapeStartX, shapeStartY)
                lasso.add(ex, shapeStartY)
                lasso.add(ex, ey)
                lasso.add(shapeStartX, ey)
            }
            SelectionShape.ELLIPSE -> {
                val (ex, ey) = constrainedCorner(cx, cy)
                lasso.clear()
                val rx = kotlin.math.abs(ex - shapeStartX) * 0.5f
                val ry = kotlin.math.abs(ey - shapeStartY) * 0.5f
                val mx = (shapeStartX + ex) * 0.5f
                val my = (shapeStartY + ey) * 0.5f
                val steps = 48
                for (i in 0 until steps) {
                    val a = (2.0 * Math.PI * i / steps).toFloat()
                    lasso.add(mx + rx * cos(a), my + ry * sin(a))
                }
            }
            SelectionShape.WAND -> Unit
        }
    }

    /** Coin opposé de la boîte : libre, ou carré (même côté sur les deux axes) une fois la forme contrainte. */
    private fun constrainedCorner(cx: Float, cy: Float): Pair<Float, Float> {
        if (!shapeConstrained) return cx to cy
        val dx = cx - shapeStartX
        val dy = cy - shapeStartY
        val side = maxOf(kotlin.math.abs(dx), kotlin.math.abs(dy))
        return (shapeStartX + if (dx < 0f) -side else side) to (shapeStartY + if (dy < 0f) -side else side)
    }

    override fun lassoEnd() {
        view.removeCallbacks(holdToConstrain)
        if (shape == SelectionShape.WAND) {
            lasso.clear()
            val engMode = mode.engineCode
            val tol = wandTolerance
            view.runOnEngine(redraw = true) { e ->
                val rc = e.selectionMagicWand(shapeStartX, shapeStartY, tol, 0, false, engMode)
                view.post {
                    if (rc >= 0) {
                        bump()
                    } else {
                        reportOp(rc)
                    }
                }
            }
            return
        }
        val xy = lasso.snapshot()
        lasso.clear()
        if (SelectionModel.isUsable(xy)) applyLasso(xy)
    }

    override fun lassoCancel() {
        view.removeCallbacks(holdToConstrain)
        shapeConstrained = false
        lasso.clear()
    }

    /** Rayon de saisie d'une poignée (pixels de toile) : zone tactile de 48 dp de diamètre. */
    private fun handleRadius(zoom: Float): Double = HANDLE_HIT_DP * density / zoom.toDouble()

    override fun transformDown(cx: Float, cy: Float, zoom: Float): Boolean {
        val g = transform ?: return false
        if (meshMode) {
            val r = handleRadius(zoom)
            var best = -1
            var bestD2 = r * r
            val indices = if (quadMode) intArrayOf(0, 2, 6, 8) else (0 until 9).toList().toIntArray()
            for (i in indices) {
                val dx = cx - meshPoints[2 * i].toDouble()
                val dy = cy - meshPoints[2 * i + 1].toDouble()
                val d2 = dx * dx + dy * dy
                if (d2 <= bestD2) {
                    bestD2 = d2
                    best = i
                }
            }
            activeMeshHandle = best
            return best >= 0
        }
        val hit = g.hitTest(cx.toDouble(), cy.toDouble(), handleRadius(zoom), rotationOffset(zoom))
        if (hit == TransformGesture.Hit.NONE) return false
        g.beginDrag(hit, cx.toDouble(), cy.toDouble())
        return true
    }

    override fun transformDrag(cx: Float, cy: Float) {
        if (meshMode) {
            if (activeMeshHandle in 0 until 9) {
                synchronized(meshPoints) {
                    meshPoints[2 * activeMeshHandle] = cx
                    meshPoints[2 * activeMeshHandle + 1] = cy
                }
                if (quadMode) interpolateQuadInnerPoints()
                pushMeshUpdate()
            }
            return
        }
        val g = transform ?: return
        g.drag(cx.toDouble(), cy.toDouble())
        pushUpdate()
    }

    override fun transformDragEnd() {
        activeMeshHandle = -1
        transform?.endDrag()
    }

    override fun transformFreeScale() {
        val g = transform ?: return
        if (g.hitCorner >= 0 && !g.freeScale) {
            g.freeScale = true
            onFreeScale()
        }
    }

    override fun transformPinch(
        prevMidX: Float,
        prevMidY: Float,
        midX: Float,
        midY: Float,
        scaleFactor: Float,
        deltaAngleRad: Float,
    ) {
        if (meshMode) return
        val g = transform ?: return
        g.pinch(
            prevMidX.toDouble(), prevMidY.toDouble(), midX.toDouble(), midY.toDouble(),
            scaleFactor.toDouble(), deltaAngleRad.toDouble(),
        )
        pushUpdate()
    }

    override fun transformCancelRequested() = cancelTransform()

    /** Distance (pixels de toile) entre le cadre et la poignée de rotation, constante à l'écran. */
    fun rotationOffset(zoom: Float): Double = ROTATE_OFFSET_DP * density / zoom.toDouble()

    companion object {
        /** Rayon de saisie d'une poignée : 24 dp, soit une zone de 48 dp. */
        const val HANDLE_HIT_DP = 24f
        const val ROTATE_OFFSET_DP = 40f
        private const val LASSO_MIN_STEP_PX = 2.5f
        private const val HOLD_TO_CONSTRAIN_MS = 500L
        private const val HOLD_TOLERANCE_DP = 6f
        private const val STALE_NS = 100_000_000L
    }
}
