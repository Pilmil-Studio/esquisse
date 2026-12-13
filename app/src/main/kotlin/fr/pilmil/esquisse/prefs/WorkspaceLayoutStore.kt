package fr.pilmil.esquisse.prefs

import android.content.Context
import androidx.datastore.core.DataStore
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.booleanPreferencesKey
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.stringPreferencesKey
import androidx.datastore.preferences.preferencesDataStore
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.map

enum class PinnedPanel { BRUSHES, COLOR, LAYERS }

enum class PanelSide { LEFT, RIGHT }

/**
 * Disposition du prototype d'espace de travail (lot G). Séparée du profil de geste et du document :
 * jamais écrite dans le feuillet. Les six raccourcis restent dans [UserPrefsData.quickMenuSlots].
 */
data class WorkspaceLayout(
    val favoriteBrushes: List<Int> = emptyList(),
    val favoriteColors: List<Int> = emptyList(),
    val pinned: PinnedPanel? = null,
    /** `null` : côté par défaut selon la latéralité. */
    val side: PanelSide? = null,
) {
    fun toggleFavoriteBrush(id: Int): WorkspaceLayout =
        copy(favoriteBrushes = toggled(favoriteBrushes, id))

    fun toggleFavoriteColor(argb: Int): WorkspaceLayout =
        copy(favoriteColors = toggled(favoriteColors, argb))

    fun canAddFavoriteBrush(id: Int): Boolean = id in favoriteBrushes || favoriteBrushes.size < MAX_FAVORITES

    fun canAddFavoriteColor(argb: Int): Boolean = argb in favoriteColors || favoriteColors.size < MAX_FAVORITES

    fun withPinned(panel: PinnedPanel?): WorkspaceLayout = copy(pinned = panel)

    fun withSide(newSide: PanelSide?): WorkspaceLayout = copy(side = newSide)

    /** « Restaurer la disposition » : favoris vides, aucun panneau épinglé, côté par défaut. */
    fun restored(): WorkspaceLayout = DEFAULT

    fun encode(): String = listOf(
        "b=" + favoriteBrushes.take(MAX_FAVORITES).joinToString(","),
        "c=" + favoriteColors.take(MAX_FAVORITES).joinToString(","),
        "p=" + pinned?.name.orEmpty(),
        "s=" + side?.name.orEmpty(),
    ).joinToString(";")

    companion object {
        const val MAX_FAVORITES = 6
        val DEFAULT = WorkspaceLayout()

        private fun <T> toggled(list: List<T>, item: T): List<T> = when {
            item in list -> list - item
            list.size >= MAX_FAVORITES -> list
            else -> list + item
        }

        /** Toute donnée illisible ramène à la disposition par défaut. */
        fun decode(raw: String?): WorkspaceLayout {
            if (raw.isNullOrBlank()) return DEFAULT
            val fields = raw.split(';').associate { part ->
                val i = part.indexOf('=')
                if (i < 0) return DEFAULT
                part.substring(0, i) to part.substring(i + 1)
            }
            val brushes = ints(fields["b"]) ?: return DEFAULT
            val colors = ints(fields["c"]) ?: return DEFAULT
            val pinnedRaw = fields["p"] ?: return DEFAULT
            val sideRaw = fields["s"] ?: return DEFAULT
            val pinned = if (pinnedRaw.isEmpty()) null else PinnedPanel.entries.firstOrNull { it.name == pinnedRaw } ?: return DEFAULT
            val side = if (sideRaw.isEmpty()) null else PanelSide.entries.firstOrNull { it.name == sideRaw } ?: return DEFAULT
            return WorkspaceLayout(brushes, colors, pinned, side)
        }

        private fun ints(raw: String?): List<Int>? {
            if (raw == null) return null
            if (raw.isEmpty()) return emptyList()
            val parsed = raw.split(',').map { it.trim().toIntOrNull() ?: return null }
            return parsed.distinct().take(MAX_FAVORITES)
        }
    }
}

private val Context.workspaceDataStore: DataStore<Preferences> by preferencesDataStore(
    name = "workspace_layout",
)

/** Interrupteur du prototype (éteint par défaut) et disposition mémorisée, dans un fichier à part. */
class WorkspaceLayoutStore(context: Context) {
    private val dataStore = context.applicationContext.workspaceDataStore

    val enabled: Flow<Boolean> = dataStore.data.map { it[KEY_ENABLED] ?: false }

    val layout: Flow<WorkspaceLayout> = dataStore.data.map { WorkspaceLayout.decode(it[KEY_LAYOUT]) }

    suspend fun setEnabled(value: Boolean) {
        dataStore.edit { it[KEY_ENABLED] = value }
    }

    suspend fun saveLayout(layout: WorkspaceLayout) {
        dataStore.edit { it[KEY_LAYOUT] = layout.encode() }
    }

    private companion object {
        val KEY_ENABLED = booleanPreferencesKey("workspace_prototype_enabled")
        val KEY_LAYOUT = stringPreferencesKey("workspace_layout")
    }
}
