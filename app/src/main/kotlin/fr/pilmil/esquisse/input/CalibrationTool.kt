package fr.pilmil.esquisse.input

/**
 * Outil d'une calibration : il désigne le profil modifié, même critère que [GestureArbiter] (le type d'outil, pas la
 * pression : un stylet sans axe de pression reste un stylet). Figé par le premier geste.
 */
class CalibrationTool {
    var isStylus: Boolean = false
        private set

    /** Faux : le geste [phase] emploie un autre outil que le premier, il est refusé. */
    fun accept(phase: Int, tool: PointerTool): Boolean {
        val stylus = tool.isStylusOrEraser()
        if (phase > 0 && stylus != isStylus) return false
        isStylus = stylus
        return true
    }
}
