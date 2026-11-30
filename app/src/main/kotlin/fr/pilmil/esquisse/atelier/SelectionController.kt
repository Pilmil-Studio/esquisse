package fr.pilmil.esquisse.atelier

import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.canvas.SelectionTouchHost
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.input.InteractionMode
import java.util.concurrent.atomic.AtomicBoolean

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

    val lasso = LassoTrace()

    /** Non nul pendant une transformation (le contenu est soulevé dans le moteur). */
    var transform by mutableStateOf<TransformGesture?>(null)
        private set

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
        val m = mode
        selectionOp({ it.selectionLasso(xy, xy.size / 2, m.engineCode) }) { model.applyLasso(xy, m.engineCode) }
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
        val m = FloatArray(6)
        g.writeMatrix(m)
        transform = null
        updateMode()
        // La sélection suit le contenu : ses polygones passent par la matrice validée (absence de sélection : inchangée).
        val moved = if (g.isIdentity) null else model.transformedSnapshot(m)
        view.runOnEngine(redraw = true) { e ->
            e.transformUpdate(m)
            val rc = e.transformCommit()
            if (rc < 0 && e.transformActive()) e.transformCancel()
            val followed = moved != null && rc >= 0 && rebuildSelection(e, moved)
            if (moved != null && rc >= 0 && !followed) e.selectionClear()
            view.post {
                if (rc >= 0) {
                    if (moved != null) {
                        if (followed) model.restore(moved) else model.clear()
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
        updateMode()
        view.runOnEngine(redraw = true) { it.transformCancel() }
    }

    /** Sortie de l'écran, changement de feuillet ou arrière-plan : on valide plutôt que de perdre le travail. */
    fun commitIfTransforming() {
        if (transform != null) commitTransform()
    }

    fun mirrorHorizontal() {
        transform?.let {
            it.mirrorHorizontal()
            pushUpdate()
        }
    }

    fun mirrorVertical() {
        transform?.let {
            it.mirrorVertical()
            pushUpdate()
        }
    }

    /** Matrice courante vers le moteur : une seule mise à jour en attente, la dernière matrice gagne. */
    private fun pushUpdate() {
        val g = transform ?: return
        synchronized(matrix) { g.writeMatrix(matrix) }
        transformVersion++
        val now = System.nanoTime()
        // Un drapeau resté levé sans rappel (rendu pas prêt) ne doit pas bloquer les mises à jour suivantes.
        if (updatePending.compareAndSet(false, true) || now - updateRequestNs > STALE_NS) {
            updateRequestNs = now
            view.runOnEngine(redraw = true) { e ->
                updatePending.set(false)
                synchronized(matrix) { System.arraycopy(matrix, 0, glMatrix, 0, 6) }
                e.transformUpdate(glMatrix)
            }
        }
    }

    // ---- Gestes (SelectionTouchHost) ----

    override fun lassoBegin(cx: Float, cy: Float) {
        lasso.clear()
        lasso.add(cx, cy)
    }

    override fun lassoMove(cx: Float, cy: Float) {
        val n = lasso.count
        if (n > 0) {
            // Pas minimal de 2,5 px d'écran, quel que soit le zoom (points historiques compris).
            val minD = LASSO_MIN_STEP_PX / view.currentTransform.zoom
            if (!SelectionModel.isFarEnough(lasso.x(n - 1), lasso.y(n - 1), cx, cy, minD)) return
        }
        lasso.add(cx, cy)
    }

    override fun lassoEnd() {
        val xy = lasso.snapshot()
        lasso.clear()
        // Moins de 3 points ou aire quasi nulle : ignoré.
        if (SelectionModel.isUsable(xy)) applyLasso(xy)
    }

    override fun lassoCancel() {
        lasso.clear()
    }

    /** Rayon de saisie d'une poignée (pixels de toile) : zone tactile de 48 dp de diamètre. */
    private fun handleRadius(zoom: Float): Double = HANDLE_HIT_DP * density / zoom.toDouble()

    override fun transformDown(cx: Float, cy: Float, zoom: Float): Boolean {
        val g = transform ?: return false
        val hit = g.hitTest(cx.toDouble(), cy.toDouble(), handleRadius(zoom), rotationOffset(zoom))
        if (hit == TransformGesture.Hit.NONE) return false
        g.beginDrag(hit, cx.toDouble(), cy.toDouble())
        return true
    }

    override fun transformDrag(cx: Float, cy: Float) {
        val g = transform ?: return
        g.drag(cx.toDouble(), cy.toDouble())
        pushUpdate()
    }

    override fun transformDragEnd() {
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
        private const val STALE_NS = 100_000_000L
    }
}
