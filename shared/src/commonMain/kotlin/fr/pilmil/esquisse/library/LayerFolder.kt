package fr.pilmil.esquisse.library

/** Dossier visuel de calques dans un feuillet. */
data class LayerFolder(val id: String, val name: String, val layerIds: List<Int>, val hidden: Boolean = false)
