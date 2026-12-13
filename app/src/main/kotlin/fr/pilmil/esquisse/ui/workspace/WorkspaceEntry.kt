package fr.pilmil.esquisse.ui.workspace

import androidx.compose.foundation.layout.Column
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.prefs.WorkspaceLayoutStore
import fr.pilmil.esquisse.ui.EsquisseColors
import fr.pilmil.esquisse.ui.SwitchRow
import kotlinx.coroutines.launch

/** Point d'entrée discret du prototype, dans l'onglet Outils de l'Atelier. Éteint par défaut. */
@Composable
fun WorkspacePrototypeEntry() {
    val context = LocalContext.current
    val store = remember { WorkspaceLayoutStore(context) }
    val enabled by store.enabled.collectAsState(initial = false)
    val scope = rememberCoroutineScope()
    Column {
        SwitchRow(stringResource(R.string.ux_g_entry_title), enabled) { scope.launch { store.setEnabled(it) } }
        Text(stringResource(R.string.ux_g_entry_desc), color = EsquisseColors.StudioMutedLight, fontSize = 11.sp)
    }
}
