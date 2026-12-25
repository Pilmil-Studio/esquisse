package fr.pilmil.esquisse

import org.junit.Assert.assertEquals
import org.junit.Test
import org.w3c.dom.Element
import java.io.File
import javax.xml.parsers.DocumentBuilderFactory

/** Les 13 locales suivent `values/` : mêmes clés, mêmes spécificateurs de format, textes bien formés. */
class LocalizationCompletenessTest {
    private class Resource(
        val key: String,
        val isPlural: Boolean,
        val isArray: Boolean,
        val translatable: Boolean,
        /** Texte par quantité (`plurals`), par rang (`string-array`) ou sous la clé vide (`string`). */
        val texts: Map<String, String>,
    )

    private val res: File by lazy {
        listOf("src/main/res", "app/src/main/res").map(::File).firstOrNull { File(it, "values").isDirectory }
            ?: error("Dossier res introuvable depuis ${File("").absolutePath}")
    }

    private val base by lazy { load("values") }
    private val translations by lazy { LOCALES.associateWith { load("values-$it") } }
    private val allFolders by lazy { mapOf("values" to base) + translations.mapKeys { "values-${it.key}" } }

    @Test
    fun localeFoldersMatchTheExpectedList() {
        val folders = res.listFiles().orEmpty()
            .filter { it.isDirectory && it.name.startsWith("values-") && !NOT_A_LOCALE.containsMatchIn(it.name) }
            .map { it.name.removePrefix("values-") }
        assertEquals(LOCALES.sorted(), folders.sorted())
    }

    @Test
    fun everyTranslatableKeyIsPresent() {
        val expected = base.filter { it.translatable }.map { it.key }
        val missing = translations.flatMap { (locale, resources) ->
            val keys = resources.map { it.key }.toSet()
            expected.filterNot { it in keys }.map { "$locale $it" }
        }
        assertNone("Clés manquantes", missing)
    }

    @Test
    fun noOrphanNorDuplicateKey() {
        val expected = base.filter { it.translatable }.map { it.key }.toSet()
        val orphans = translations.flatMap { (locale, resources) ->
            resources.filterNot { it.key in expected }.map { "$locale ${it.key}" }
        }
        assertNone("Clés orphelines ou non traduisibles", orphans)
        val duplicates = allFolders.flatMap { (folder, resources) ->
            resources.groupBy { it.key }.filterValues { it.size > 1 }.keys.map { "$folder $it" }
        }
        assertNone("Clés en double", duplicates)
    }

    @Test
    fun formatSpecifiersMatchTheDefaultLocale() {
        val reference = base.associateBy { it.key }
        val mismatches = translations.flatMap { (locale, resources) ->
            resources.flatMap { resource ->
                val source = reference[resource.key]?.texts.orEmpty()
                resource.texts.mapNotNull { (slot, text) ->
                    val original = source[slot] ?: source[OTHER] ?: return@mapNotNull null
                    val wanted = specifiers(original)
                    val found = specifiers(text)
                    if (wanted == found) null else "$locale ${resource.key} $slot : $found au lieu de $wanted"
                }
            }
        }
        assertNone("Spécificateurs de format différents", mismatches)
    }

    @Test
    fun everyPluralHasOther() {
        val incomplete = allFolders.flatMap { (folder, resources) ->
            resources.filter { it.isPlural && OTHER !in it.texts }.map { "$folder ${it.key}" }
        }
        assertNone("Pluriels sans quantité « other »", incomplete)
    }

    @Test
    fun slavicPluralsHaveAllFourForms() {
        val incomplete = SLAVIC_LOCALES.flatMap { locale ->
            translations[locale].orEmpty()
                .filter { it.isPlural }
                .mapNotNull { resource ->
                    val missing = SLAVIC_QUANTITIES.filterNot { it in resource.texts }
                    if (missing.isEmpty()) null else "$locale ${resource.key} : ${missing.joinToString()}"
                }
        }
        assertNone("Formes plurielles slaves manquantes", incomplete)
    }

    @Test
    fun stringArraysMatchDefaultLength() {
        val reference = base.filter { it.isArray && it.translatable }.associateBy { it.key }
        val mismatches = translations.flatMap { (locale, resources) ->
            resources.filter { it.isArray }.mapNotNull { resource ->
                val expected = reference[resource.key]?.texts?.size ?: return@mapNotNull null
                val found = resource.texts.size
                if (found == expected) null else "$locale ${resource.key} : $found au lieu de $expected"
            }
        }
        assertNone("Tableaux de longueur différente", mismatches)
    }

    @Test
    fun noBlankTextNorUnescapedApostrophe() {
        val texts = allFolders.flatMap { (folder, resources) ->
            resources.flatMap { resource ->
                resource.texts.map { (slot, text) -> "$folder ${resource.key} $slot" to text.trim() }
            }
        }
        assertNone("Textes vides", texts.filter { it.second.isEmpty() || it.second == "\"\"" }.map { it.first })
        assertNone("Apostrophes non échappées", texts.filter { hasBareApostrophe(it.second) }.map { it.first })
    }

    private fun load(folder: String): List<Resource> {
        val files = File(res, folder).listFiles { file -> file.extension == "xml" && file.name != "themes.xml" }
        return files.orEmpty().sortedBy { it.name }.flatMap(::parse)
    }

    private fun parse(file: File): List<Resource> {
        val root = DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(file).documentElement
        return root.childElements().filter { it.tagName in TYPES }.map { element ->
            Resource(
                key = "${element.tagName}/${element.getAttribute("name")}",
                isPlural = element.tagName == "plurals",
                isArray = element.tagName == "string-array",
                translatable = element.getAttribute("translatable") != "false",
                texts = textsOf(element),
            )
        }
    }

    private fun textsOf(element: Element): Map<String, String> {
        if (element.tagName == "string") return mapOf("" to element.textContent)
        return element.childElements().withIndex().associate { (index, item) ->
            item.getAttribute("quantity").ifEmpty { "$index" } to item.textContent
        }
    }

    private fun Element.childElements(): List<Element> =
        (0 until childNodes.length).mapNotNull { childNodes.item(it) as? Element }

    private fun specifiers(text: String): List<String> =
        SPECIFIER.findAll(text).map { it.value }.filterNot { it.endsWith('%') }.sorted().toList()

    /** Une apostrophe doit être précédée de `\` ou se trouver entre guillemets doubles non échappés. */
    private fun hasBareApostrophe(text: String): Boolean {
        var quoted = false
        var escaped = false
        for (char in text) {
            when {
                escaped -> escaped = false
                char == '\\' -> escaped = true
                char == '"' -> quoted = !quoted
                char == '\'' && !quoted -> return true
            }
        }
        return false
    }

    private fun assertNone(label: String, violations: List<String>) {
        val detail = violations.take(MAX_REPORTED).joinToString("\n")
        assertEquals("$label (${violations.size}) :\n$detail", 0, violations.size)
    }

    private companion object {
        val LOCALES = listOf("fr", "de", "es", "in", "it", "ja", "ko", "nl", "pl", "pt-rBR", "uk", "zh-rCN", "zh-rTW")
        val SLAVIC_LOCALES = listOf("pl", "uk")
        val SLAVIC_QUANTITIES = listOf("one", "few", "many", OTHER)
        val TYPES = setOf("string", "plurals", "string-array")
        val NOT_A_LOCALE = Regex("""^values-(night|v\d|sw\d|w\d)""")
        // Sans le drapeau espace : « 60 %, se activa » serait lu comme un spécificateur.
        val SPECIFIER = Regex("""%(?:\d+\$)?[-+#0,(]*(?:\d+)?(?:\.\d+)?[sdfoxegScCbBhHaA%]""")
        const val OTHER = "other"
        const val MAX_REPORTED = 40
    }
}
