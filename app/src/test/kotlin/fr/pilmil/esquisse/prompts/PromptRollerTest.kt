package fr.pilmil.esquisse.prompts

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.random.Random

class PromptRollerTest {

    @Test
    fun rollerNeverRepeatsImmediately() {
        val prompts = (1..32).map { "Prompt $it" }
        val roller = PromptRoller(prompts, Random(42))
        var prev = roller.next()
        repeat(500) {
            val next = roller.next()
            assertNotEquals(prev, next)
            prev = next
        }
    }

    @Test
    fun singleItemRollerAlwaysReturnsSameItem() {
        val roller = PromptRoller(listOf("Only prompt"), Random(0))
        repeat(5) {
            assertEquals("Only prompt", roller.next())
        }
    }

    @Test(expected = IllegalArgumentException::class)
    fun emptyCatalogIsRejected() {
        PromptRoller<String>(emptyList())
    }
}
