package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.LayerKind
import fr.pilmil.esquisse.engine.AdjustV2
import fr.pilmil.esquisse.engine.TextLayerInfo

/**
 * Actions d'un calque propres aux réglages et au texte : le panneau Réglages (aperçu, application, calque de
 * réglage) et, sur un calque texte, la reprise du texte dans l'outil Texte.
 */
@Composable
internal fun StudioLayerActions(controller: AtelierController, layerId: Int) {
    val studio = controller.studio
    var kind by remember(layerId) { mutableStateOf(LayerKind.PIXELS) }
    var adjust by remember(layerId) { mutableStateOf<AdjustV2?>(null) }
    var text by remember(layerId) { mutableStateOf<TextLayerInfo?>(null) }
    var showAdjust by remember(layerId) { mutableStateOf(false) }
    LaunchedEffect(layerId) {
        studio.probeLayer(layerId) { k, a, t ->
            kind = k
            adjust = a
            text = t
        }
    }
    if (kind == LayerKind.VECTOR) return
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
        if (kind == LayerKind.TEXT) {
            AtelierChip(stringResource(R.string.text_edit_layer), false) {
                text?.let { studio.onEditText(layerId, it) }
            }
        } else {
            AtelierChip(stringResource(R.string.adjust_title), showAdjust) {
                // Les pixels du calque actif reçoivent l'aperçu : on le sélectionne avant d'ouvrir le panneau.
                if (!showAdjust && kind == LayerKind.PIXELS) controller.selectLayer(layerId)
                showAdjust = !showAdjust
            }
        }
    }
    if (showAdjust && kind != LayerKind.TEXT) {
        AdjustPanel(studio, layerId, kind, adjust) { showAdjust = false }
    }
}
