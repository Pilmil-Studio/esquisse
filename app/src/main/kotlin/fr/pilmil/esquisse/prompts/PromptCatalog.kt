package fr.pilmil.esquisse.prompts

import kotlin.random.Random

/**
 * Tirage aléatoire d'amorces créatives garantissant l'absence de répétition immédiate
 * (lorsque le catalogue contient au moins 2 consignes).
 */
class PromptRoller<T>(
    private val items: List<T>,
    private val random: Random = Random.Default,
) {
    private var lastIndex: Int = -1

    init {
        require(items.isNotEmpty()) { "Le catalogue d'amorces ne peut pas être vide" }
    }

    fun next(): T {
        if (items.size == 1) {
            lastIndex = 0
            return items[0]
        }
        var candidate = random.nextInt(items.size)
        if (candidate == lastIndex) {
            candidate = (candidate + 1 + random.nextInt(items.size - 1)) % items.size
        }
        lastIndex = candidate
        return items[candidate]
    }
}
