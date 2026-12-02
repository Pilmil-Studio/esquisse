package fr.pilmil.esquisse.prefs

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class AppLocaleManagerTest {

    @Test
    fun supportedLanguagesIncludeAllExpectedLocales() {
        val tags = AppLocaleManager.supportedLanguages.map { it.tag }.toSet()
        val expected = setOf("en", "fr", "es", "pt-BR", "de", "it", "nl", "pl", "uk", "id", "ja", "ko", "zh-CN", "zh-TW")
        assertTrue(tags.containsAll(expected))
        assertEquals(expected.size, tags.size)
    }

    @Test
    fun normalizeTagHandlesRegionalAndLegacyTags() {
        assertEquals("fr", AppLocaleManager.normalizeTag(" FR "))
        assertEquals("fr", AppLocaleManager.normalizeTag("fr-FR"))
        assertEquals("pt-BR", AppLocaleManager.normalizeTag("pt_br"))
        assertEquals("zh-CN", AppLocaleManager.normalizeTag("zh-Hans-CN"))
        assertEquals("zh-TW", AppLocaleManager.normalizeTag("zh-Hant-TW"))
        assertEquals("id", AppLocaleManager.normalizeTag("in"))
        assertEquals("id", AppLocaleManager.normalizeTag("id-ID"))
        assertEquals("", AppLocaleManager.normalizeTag(""))
        assertEquals("", AppLocaleManager.normalizeTag("xx"))
    }
}
