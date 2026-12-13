package fr.pilmil.esquisse.ui.workspace

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import fr.pilmil.esquisse.prefs.PinnedPanel

/** Compteurs de l'essai, en mémoire seulement : rien n'est écrit ni envoyé. */
data class TrialCounts(
    val brushOpens: Int = 0,
    val colorOpens: Int = 0,
    val layerOpens: Int = 0,
    val switches: Int = 0,
    val favoriteUses: Int = 0,
) {
    val panelOpens: Int get() = brushOpens + colorOpens + layerOpens

    fun opened(panel: PinnedPanel): TrialCounts = when (panel) {
        PinnedPanel.BRUSHES -> copy(brushOpens = brushOpens + 1)
        PinnedPanel.COLOR -> copy(colorOpens = colorOpens + 1)
        PinnedPanel.LAYERS -> copy(layerOpens = layerOpens + 1)
    }

    fun switched(): TrialCounts = copy(switches = switches + 1)

    fun favoriteUsed(): TrialCounts = copy(favoriteUses = favoriteUses + 1)
}

object WorkspaceTrial {
    var counts by mutableStateOf(TrialCounts())
        private set

    fun opened(panel: PinnedPanel) { counts = counts.opened(panel) }

    fun switched() { counts = counts.switched() }

    fun favoriteUsed() { counts = counts.favoriteUsed() }

    fun reset() { counts = TrialCounts() }
}
