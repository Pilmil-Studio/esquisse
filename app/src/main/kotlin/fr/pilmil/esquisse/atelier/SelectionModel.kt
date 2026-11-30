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

    companion object {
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
