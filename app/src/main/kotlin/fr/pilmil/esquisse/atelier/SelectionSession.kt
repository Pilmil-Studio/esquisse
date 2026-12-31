package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EngineExtras
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.SelectionEngine

/** Boîte englobante de la sélection, en pixels de toile. */
data class SelectionBounds(val x: Float, val y: Float, val width: Float, val height: Float)

/** Copie figée de la sélection du moteur, publiée vers l'interface après chaque opération. */
class SelectionState(
    /** Aucune sélection : le moteur travaille sur tout le calque. */
    val whole: Boolean = true,
    val inverted: Boolean = false,
    val polygons: List<SelectionPolygon> = emptyList(),
    val featherPx: Float = 0f,
    val expandPx: Float = 0f,
    /**
     * Faux après la baguette magique : le moteur garde son contour pour lui, [polygons] n'en montre que la boîte. Une
     * telle sélection ne peut pas être renvoyée au moteur à l'identique.
     */
    val exactContour: Boolean = true,
    val bounds: SelectionBounds? = null,
)

/** Résultat d'une opération isolée. */
sealed interface IsolatedResult {
    /** Rien n'a été touché : la sélection en place n'aurait pas pu être rétablie. */
    data object Refused : IsolatedResult

    /** [rc] : code du moteur ; [restored] faux si la sélection précédente n'a pas pu être rétablie (elle est vidée). */
    data class Done(val rc: Int, val restored: Boolean) : IsolatedResult
}

/**
 * Seul point de passage des modifications de la sélection, sur le thread du moteur. Le moteur ne donne à lire que la
 * boîte englobante : cette classe tient à jour ce qu'il a reçu (contours, contour progressif, dilatation), et n'enregistre
 * un changement qu'après son accord.
 */
class SelectionSession {
    private val model = SelectionModel()
    private var featherPx = 0f
    private var expandPx = 0f
    private var exact = true
    private val box = FloatArray(4)

    /** La sélection peut être rejouée à l'identique (ou il n'y en a pas). */
    val canRestore: Boolean get() = model.whole || exact

    fun lasso(e: SelectionEngine, xy: FloatArray, mode: Int): Int {
        val rc = e.selectionLasso(xy, xy.size / 2, mode)
        if (rc < 0) return rc
        // Remplacer, ou ajouter sans sélection : description neuve dans le moteur, réglages remis à zéro.
        if (mode == EsquisseConstants.SELECTION_REPLACE || (model.whole && mode == EsquisseConstants.SELECTION_ADD)) {
            resetShape()
        }
        model.applyLasso(xy, mode)
        return rc
    }

    fun magicWand(
        e: SelectionEngine,
        cx: Float,
        cy: Float,
        tolerance: Float,
        mode: Int,
        gapPx: Int = 0,
        referenceAll: Boolean = false,
    ): Int {
        val rc = e.selectionMagicWand(cx, cy, tolerance, gapPx, referenceAll, mode)
        if (rc < 0) return rc
        val fresh = mode == EsquisseConstants.SELECTION_REPLACE || model.whole
        // Retirer d'une absence de sélection : le moteur ne change rien.
        if (fresh && mode == EsquisseConstants.SELECTION_SUBTRACT) return rc
        if (fresh) resetShape()
        // La boîte ne grandit qu'en ajoutant à une sélection non inversée ; ailleurs les contours connus restent justes
        // à la zone de la baguette près.
        if (fresh || (mode == EsquisseConstants.SELECTION_ADD && !model.inverted)) {
            rawBounds(e)?.let { model.applyLasso(rectangle(it), EsquisseConstants.SELECTION_REPLACE) }
        }
        exact = false
        return rc
    }

    fun fromLayerAlpha(e: SelectionEngine, layerId: Int, mode: Int): Int {
        val rc = e.selectionFromLayerAlpha(layerId, mode)
        if (rc < 0) return rc
        val fresh = mode == EsquisseConstants.SELECTION_REPLACE || model.whole
        if (fresh && mode == EsquisseConstants.SELECTION_SUBTRACT) return rc
        if (fresh) resetShape()
        if (fresh || (mode == EsquisseConstants.SELECTION_ADD && !model.inverted)) {
            rawBounds(e)?.let { model.applyLasso(rectangle(it), EsquisseConstants.SELECTION_REPLACE) }
        }
        exact = false
        return rc
    }

    internal fun restoreNamed(e: fr.pilmil.esquisse.engine.EsquisseEngine, bytes: ByteArray): Int {
        val rc = e.restoreNamedSelection(bytes)
        if (rc < 0) return rc
        val input = java.nio.ByteBuffer.wrap(bytes).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        input.get() // Version contrôlée par le moteur.
        val kind = input.get().toInt()
        featherPx = if (kind == 2 || kind == 4) input.float else 0f
        expandPx = if (kind == 3 || kind == 4) input.float else 0f
        val inverted = input.get().toInt() != 0
        val polygons = List(input.int) {
            val subtract = input.get().toInt() == 2
            val points = FloatArray(input.int * 2) { input.float }
            SelectionPolygon(points, subtract)
        }
        model.restore(SelectionModel.Snapshot(inverted, polygons))
        exact = true
        return rc
    }

    fun selectAll(e: SelectionEngine): Int = e.selectionAll().alsoIfOk {
        resetShape()
        model.selectAll()
    }

    fun invert(e: SelectionEngine): Int = e.selectionInvert().alsoIfOk {
        if (model.whole) resetShape()
        model.invert()
    }

    fun clear(e: SelectionEngine): Int = e.selectionClear().alsoIfOk { forget() }

    /** Sans sélection, le moteur ignore l'appel : le réglage reste à zéro. */
    fun feather(e: SelectionEngine, radiusPx: Float): Int {
        val radius = radiusPx.coerceIn(0f, EngineExtras.SELECTION_FEATHER_MAX_PX)
        return e.selectionFeather(radius).alsoIfOk { if (!model.whole) featherPx = radius }
    }

    /** Dilate ou contracte de [deltaPx] par rapport à l'état affiché ; le moteur attend une valeur absolue. */
    fun expandBy(e: SelectionEngine, deltaPx: Float): Int {
        val limit = EngineExtras.SELECTION_EXPAND_MAX_PX
        val target = (expandPx + deltaPx).coerceIn(-limit, limit)
        return e.selectionExpand(target).alsoIfOk { if (!model.whole) expandPx = target }
    }

    /**
     * Exécute [op] avec le seul contour [xy] pour sélection, puis rétablit celle qui était en place. Quand elle ne peut
     * pas l'être (voir [SelectionState.exactContour]), refuse avant de toucher à quoi que ce soit.
     */
    fun isolated(e: SelectionEngine, xy: FloatArray, op: (SelectionEngine) -> Int): IsolatedResult {
        if (!canRestore) return IsolatedResult.Refused
        val selected = e.selectionLasso(xy, xy.size / 2, EsquisseConstants.SELECTION_REPLACE)
        if (selected < 0) return IsolatedResult.Done(selected, restored = true)
        val rc = op(e)
        return IsolatedResult.Done(rc, restored = replay(e))
    }

    /**
     * La sélection suit un contenu transformé par la matrice [m]. Un contour inconnu ne peut pas la suivre : elle est
     * alors vidée plutôt que laissée au mauvais endroit. Renvoie faux dans ce cas.
     */
    fun follow(e: SelectionEngine, m: FloatArray): Boolean {
        if (model.whole) return true
        val moved = if (exact) model.transformedSnapshot(m) else null
        if (moved == null) {
            clear(e)
            return false
        }
        model.restore(moved)
        return replay(e)
    }

    fun state(e: SelectionEngine): SelectionState = SelectionState(
        whole = model.whole,
        inverted = model.inverted,
        polygons = model.polygons.toList(),
        featherPx = featherPx,
        expandPx = expandPx,
        exactContour = exact,
        bounds = expandedBounds(e),
    )

    /**
     * Renvoie au moteur la description en mémoire : désélectionner, partir d'une sélection vide (inverser une absence de
     * sélection), rejouer chaque contour dans l'ordre, puis inversion et réglages. Au premier refus, tout est vidé.
     */
    private fun replay(e: SelectionEngine): Boolean {
        if (e.selectionClear() < 0) return false
        if (model.whole) return true
        val ok = e.selectionInvert() >= 0 &&
            model.polygons.all { p ->
                val mode = if (p.subtract) EsquisseConstants.SELECTION_SUBTRACT else EsquisseConstants.SELECTION_ADD
                e.selectionLasso(p.xy, p.pointCount, mode) >= 0
            } &&
            (!model.inverted || e.selectionInvert() >= 0) &&
            (featherPx == 0f || e.selectionFeather(featherPx) >= 0) &&
            (expandPx == 0f || e.selectionExpand(expandPx) >= 0)
        if (!ok) {
            e.selectionClear()
            forget()
        }
        return ok
    }

    private fun forget() {
        resetShape()
        model.clear()
    }

    private fun resetShape() {
        featherPx = 0f
        expandPx = 0f
        exact = true
    }

    private fun rawBounds(e: SelectionEngine): SelectionBounds? =
        if (e.selectionBounds(box)) SelectionBounds(box[0], box[1], box[2], box[3]) else null

    /** La boîte du moteur est celle des contours : la dilatation s'y ajoute, bornée à la toile. */
    private fun expandedBounds(e: SelectionEngine): SelectionBounds? {
        val raw = rawBounds(e) ?: return null
        if (expandPx == 0f || model.inverted) return raw
        val x0 = (raw.x - expandPx).coerceAtLeast(0f)
        val y0 = (raw.y - expandPx).coerceAtLeast(0f)
        val x1 = (raw.x + raw.width + expandPx).coerceAtMost(e.canvasWidth.toFloat())
        val y1 = (raw.y + raw.height + expandPx).coerceAtMost(e.canvasHeight.toFloat())
        return if (x1 <= x0 || y1 <= y0) null else SelectionBounds(x0, y0, x1 - x0, y1 - y0)
    }

    private fun rectangle(b: SelectionBounds): FloatArray =
        floatArrayOf(b.x, b.y, b.x + b.width, b.y, b.x + b.width, b.y + b.height, b.x, b.y + b.height)

    private inline fun Int.alsoIfOk(change: () -> Unit): Int {
        if (this >= 0) change()
        return this
    }
}
