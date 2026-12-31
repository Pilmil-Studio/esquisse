package fr.pilmil.esquisse.library

import java.io.File

/** Place occupée sur le disque par un feuillet (document, journal, vignette, images liées). */
fun sheetDiskBytes(dir: File): Long = dir.walkTopDown().filter { it.isFile }.sumOf { it.length() }
