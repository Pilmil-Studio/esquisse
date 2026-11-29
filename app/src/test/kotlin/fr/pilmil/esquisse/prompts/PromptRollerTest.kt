package fr.pilmil.esquisse.prompts

import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.random.Random

class PromptRollerTest {

    @Test
    fun catalogHasAtLeastThirtyBilingualPrompts() {
        assertTrue(PromptCatalog.entries.size >= 30)
        assertTrue(PromptCatalog.entries.all { it.fr.isNotBlank() && it.en.isNotBlank() })
        assertEqualsSize(PromptCatalog.forLanguage("fr"), PromptCatalog.forLanguage("en"))
    }

    @Test
    fun rollerNeverRepeatsImmediately() {
        val roller = PromptRoller(PromptCatalog.forLanguage("fr"), Random(42))
        var prev = roller.next()
        repeat(500) {
            val next = roller.next()
            assertNotEquals(prev, next)
            prev = next
        }
    }

    private fun assertEqualsSize(a: List<String>, b: List<String>) {
        assertTrue(a.size == b.size && a.size >= 30)
    }
}
