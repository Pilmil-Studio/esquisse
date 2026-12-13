package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.EsquisseConstants
import kotlin.math.abs

/** Mode courant du lasso : la barre d'actions le fait tourner Nouveau, Ajouter, Retirer. */
enum class SelectionMode(val engineCode: Int) {
    NEW(EsquisseConstants.SELECTION_REPLACE),
    ADD(EsquisseConstants.SELECTION_ADD),
    SUBTRACT(EsquisseConstants.SELECTION_SUBTRACT),
    ;

    fun next(): SelectionMode = entries[(ordinal + 1) % entries.size]
}

/** Raison empêchant l'exécution d'une action directe du lasso sur le calque actif. */
enum class SelectionLayerBlock { LAYER_LOCKED, ALPHA_LOCKED }

/**
 * Action automatique dès qu'un contour du lasso se ferme : sélectionner (par défaut), remplir avec la couleur active
 * ou effacer le contenu entouré en une seule étape d'annulation.
 */
enum class SelectionAutoAction {
    SELECT,
    FILL,
    ERASE,
    ;

    fun toggle(target: SelectionAutoAction): SelectionAutoAction =
        if (target == SELECT || this == target) SELECT else target

    /**
     * Vérifie les verrous du calque actif avant d'exécuter l'action : un calque verrouillé bloque remplir comme effacer ;
     * le verrouillage alpha autorise le remplissage (il peint sur les pixels existants) mais bloque l'effacement.
     */
    fun layerBlock(layerLocked: Boolean, alphaLocked: Boolean): SelectionLayerBlock? = when {
        this == SELECT -> null
        layerLocked -> SelectionLayerBlock.LAYER_LOCKED
        this == ERASE && alphaLocked -> SelectionLayerBlock.ALPHA_LOCKED
        else -> null
    }
}

/** Contour fermé en coordonnées de toile (x0, y0, x1, y1...) ; [subtract] = retire du support au lieu d'y ajouter. */
class SelectionPolygon(val xy: FloatArray, val subtract: Boolean) {
    val pointCount: Int get() = xy.size / 2
}

/**
 * Description de la sélection côté appli : liste de polygones en coordonnées de toile avec leur mode, drapeau
 * d'inversion, mode courant du lasso. Reflète exactement ce que reçoit le moteur (`Engine::selectionLasso`,
 * `selectionAll`, `selectionInvert`, `selectionClear`) : l'appli ne l'applique qu'après un code ES_OK du moteur.
 * Classe pure, sans Android ; la couverture (masque) reste calculée par le moteur.
 */
class SelectionModel {
    /** Copie figée de la description, pour la rejouer au moteur depuis un autre thread. */
    class Snapshot(val inverted: Boolean, val polygons: List<SelectionPolygon>)

    /** true = « pas de sélection » : le moteur travaille alors sur tout le calque. */
    var whole: Boolean = true
        private set

    var inverted: Boolean = false
        private set

    var mode: SelectionMode = SelectionMode.NEW

    private val polys = ArrayList<SelectionPolygon>()
    val polygons: List<SelectionPolygon> get() = polys

    val hasSelection: Boolean get() = !whole

    /** Remplace / ajoute / retire un contour déjà validé par [isUsable] ; même règle que le moteur. */
    fun applyLasso(xy: FloatArray, engineMode: Int = mode.engineCode) {
        if (engineMode == EsquisseConstants.SELECTION_SUBTRACT && whole) return
        if (engineMode == EsquisseConstants.SELECTION_REPLACE || whole) {
            polys.clear()
            polys.add(SelectionPolygon(xy, subtract = false))
            whole = false
            inverted = false
            return
        }
        // L'inversion s'applique après les polygones : ajouter à une sélection inversée revient à retirer du support.
        val add = engineMode == EsquisseConstants.SELECTION_ADD
        polys.add(SelectionPolygon(xy, subtract = add == inverted))
    }

    fun selectAll() {
        polys.clear()
        whole = false
        inverted = true
    }

    /** Sans sélection, l'inverse est une sélection vide (comme le moteur). */
    fun invert() {
        if (whole) {
            polys.clear()
            whole = false
            inverted = false
        } else {
            inverted = !inverted
        }
    }

    fun clear() {
        polys.clear()
        whole = true
        inverted = false
    }

    /**
     * La description après une transformation de matrice [m] = {a, b, c, d, tx, ty} du moteur
     * (x' = a·x + c·y + tx, y' = b·x + d·y + ty) : chaque polygone est transformé, modes et inversion gardés.
     * Une absence de sélection ne change pas : renvoie null.
     */
    fun transformedSnapshot(m: FloatArray): Snapshot? {
        if (whole) return null
        val out = polys.map { p ->
            val xy = FloatArray(p.xy.size)
            var i = 0
            while (i < xy.size) {
                val x = p.xy[i]
                val y = p.xy[i + 1]
                xy[i] = m[0] * x + m[2] * y + m[4]
                xy[i + 1] = m[1] * x + m[3] * y + m[5]
                i += 2
            }
            SelectionPolygon(xy, p.subtract)
        }
        return Snapshot(inverted, out)
    }

    /** Remplace la description par [snapshot] (la sélection du moteur a été reconstruite à l'identique). */
    fun restore(snapshot: Snapshot) {
        polys.clear()
        polys.addAll(snapshot.polygons)
        whole = false
        inverted = snapshot.inverted
    }

    companion object {
        /** Vrai si (x, y) est à au moins [minStep] de (lastX, lastY) : pas minimal entre deux points du lasso. */
        fun isFarEnough(lastX: Float, lastY: Float, x: Float, y: Float, minStep: Float): Boolean {
            val dx = x - lastX
            val dy = y - lastY
            return dx * dx + dy * dy >= minStep * minStep
        }

        /** Aire minimale (pixels de toile au carré) d'un contour retenu : en dessous, c'est un tapotement. */
        const val MIN_AREA_PX2 = 16f

        /** Aire absolue (formule du lacet) d'un contour fermé implicitement. */
        fun area(xy: FloatArray, nPoints: Int = xy.size / 2): Float {
            var s = 0.0
            for (i in 0 until nPoints) {
                val j = (i + 1) % nPoints
                s += xy[2 * i].toDouble() * xy[2 * j + 1] - xy[2 * j].toDouble() * xy[2 * i + 1]
            }
            return (abs(s) * 0.5).toFloat()
        }

        /** Rejette les contours de moins de 3 points, non finis ou d'aire quasi nulle. */
        fun isUsable(xy: FloatArray, nPoints: Int = xy.size / 2): Boolean {
            if (nPoints < 3 || xy.size < nPoints * 2) return false
            for (i in 0 until nPoints * 2) {
                if (!xy[i].isFinite()) return false
            }
            return area(xy, nPoints) >= MIN_AREA_PX2
        }
    }
}
