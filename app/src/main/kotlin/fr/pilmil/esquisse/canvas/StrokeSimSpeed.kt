package fr.pilmil.esquisse.canvas

import fr.pilmil.esquisse.prefs.GestureProfiles

/** Range dans le lot la plage de vitesse calibrée du profil de l'outil (thread UI, au début du trait). */
internal fun StrokeRenderBatch.takeSimSpeed(profiles: GestureProfiles, isStylus: Boolean) {
    val s = profiles.effectiveFor(isStylus).settings
    simSpeedMin = s.simSpeedMin
    simSpeedRange = s.simSpeedRange
}

/**
 * Sur le thread GL : la plage du lot est posée avant l'ouverture du trait, que le moteur fige à ce moment. Envoyée
 * par une autre file, elle arriverait après le premier trait qui suit un changement d'outil.
 */
internal inline fun StrokeRenderBatch.beginWithSimSpeed(
    setSimSpeed: (Float, Float) -> Int,
    begin: () -> Int,
): Int {
    setSimSpeed(simSpeedMin, simSpeedRange)
    return begin()
}
