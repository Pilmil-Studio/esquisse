package fr.pilmil.esquisse.library

/**
 * Parseur et sérialiseur JSON minimaliste en Kotlin pur (sans dépendance Android ni tierce)
 * pour lire et écrire `meta.json` de manière sûre et testable sur JVM.
 */
object SimpleJson {

    /** Bien au-delà de ce que l'appli écrit ; évite qu'un fichier reçu épuise la pile à l'analyse. */
    private const val MAX_DEPTH = 64

    fun parseObjectOrNull(text: String): Map<String, Any?>? {
        if (text.isBlank()) return null
        val parser = Parser(text)
        return try {
            parser.skipWhitespace()
            val value = parser.parseObject() ?: return null
            parser.skipWhitespace()
            if (parser.isAtEnd()) value else null
        } catch (_: RuntimeException) {
            null
        }
    }

    fun formatObject(fields: Map<String, Any?>): String {
        val sb = StringBuilder()
        appendJsonObject(sb, fields, indent = 0, pretty = true)
        return sb.toString()
    }

    fun formatCompactObject(fields: Map<String, Any?>): String {
        val sb = StringBuilder()
        appendJsonObject(sb, fields, indent = 0, pretty = false)
        return sb.toString()
    }

    private fun appendJsonObject(
        sb: StringBuilder,
        fields: Map<*, *>,
        indent: Int,
        pretty: Boolean,
    ) {
        if (fields.isEmpty()) {
            sb.append("{}")
            return
        }
        sb.append('{')
        if (pretty) sb.append('\n')
        val entries = fields.entries.toList()
        entries.forEachIndexed { idx, (key, value) ->
            if (pretty) repeat(indent + 2) { sb.append(' ') }
            appendJsonString(sb, key.toString())
            sb.append(if (pretty) ": " else ":")
            appendJsonValue(sb, value, indent + 2, pretty)
            if (idx < entries.lastIndex) sb.append(',')
            if (pretty) sb.append('\n')
        }
        if (pretty) repeat(indent) { sb.append(' ') }
        sb.append('}')
    }

    private fun appendJsonArray(
        sb: StringBuilder,
        items: List<*>,
        indent: Int,
        pretty: Boolean,
    ) {
        if (items.isEmpty()) {
            sb.append("[]")
            return
        }
        sb.append('[')
        items.forEachIndexed { idx, item ->
            appendJsonValue(sb, item, indent, pretty)
            if (idx < items.lastIndex) sb.append(',')
        }
        sb.append(']')
    }

    private fun appendJsonValue(
        sb: StringBuilder,
        value: Any?,
        indent: Int = 0,
        pretty: Boolean = false,
    ) {
        when (value) {
            null -> sb.append("null")
            is Boolean -> sb.append(if (value) "true" else "false")
            is Int -> sb.append(value)
            is Long -> sb.append(value)
            is Float -> sb.append(if (value.isFinite()) value else 0f)
            is Double -> sb.append(if (value.isFinite()) value else 0.0)
            is Map<*, *> -> appendJsonObject(sb, value, indent, pretty)
            is List<*> -> appendJsonArray(sb, value, indent, pretty)
            else -> appendJsonString(sb, value.toString())
        }
    }

    private fun appendJsonString(sb: StringBuilder, s: String) {
        sb.append('"')
        for (ch in s) {
            when (ch) {
                '"' -> sb.append("\\\"")
                '\\' -> sb.append("\\\\")
                '\b' -> sb.append("\\b")
                '\u000C' -> sb.append("\\f")
                '\n' -> sb.append("\\n")
                '\r' -> sb.append("\\r")
                '\t' -> sb.append("\\t")
                else -> if (ch.code < 0x20) {
                    sb.append("\\u").append(ch.code.toString(16).padStart(4, '0'))
                } else {
                    sb.append(ch)
                }
            }
        }
        sb.append('"')
    }

    private class Parser(private val src: String) {
        private var pos = 0
        private var depth = 0

        fun isAtEnd(): Boolean = pos >= src.length

        fun skipWhitespace() {
            while (pos < src.length && src[pos].isWhitespace()) {
                pos++
            }
        }

        fun parseObject(): Map<String, Any?>? {
            skipWhitespace()
            if (pos >= src.length || src[pos] != '{') return null
            pos++
            val map = LinkedHashMap<String, Any?>()
            skipWhitespace()
            if (pos < src.length && src[pos] == '}') {
                pos++
                return map
            }
            while (pos < src.length) {
                skipWhitespace()
                val key = parseString() ?: return null
                skipWhitespace()
                if (pos >= src.length || src[pos] != ':') return null
                pos++
                skipWhitespace()
                val value = parseValue()
                map[key] = value
                skipWhitespace()
                if (pos >= src.length) return null
                when (src[pos]) {
                    ',' -> pos++
                    '}' -> {
                        pos++
                        return map
                    }
                    else -> return null
                }
            }
            return null
        }

        private fun parseValue(): Any? {
            skipWhitespace()
            check(pos < src.length) { "EOF" }
            return when (val ch = src[pos]) {
                '"' -> parseString() ?: error("Bad string")
                '{' -> nested { parseObject() ?: error("Bad object") }
                '[' -> nested { parseArray() ?: error("Bad array") }
                't' -> parseLiteral("true", true)
                'f' -> parseLiteral("false", false)
                'n' -> parseLiteral("null", null)
                '-', in '0'..'9' -> parseNumber()
                else -> error("Unexpected char: $ch")
            }
        }

        private fun <T> nested(parse: () -> T): T {
            check(++depth <= MAX_DEPTH) { "Too deep" }
            return parse().also { depth-- }
        }

        private fun parseArray(): List<Any?>? {
            if (pos >= src.length || src[pos] != '[') return null
            pos++
            val list = ArrayList<Any?>()
            skipWhitespace()
            if (pos < src.length && src[pos] == ']') {
                pos++
                return list
            }
            while (pos < src.length) {
                list.add(parseValue())
                skipWhitespace()
                if (pos >= src.length) return null
                when (src[pos]) {
                    ',' -> pos++
                    ']' -> {
                        pos++
                        return list
                    }
                    else -> return null
                }
            }
            return null
        }

        private fun parseString(): String? {
            if (pos >= src.length || src[pos] != '"') return null
            pos++
            val sb = StringBuilder()
            while (pos < src.length) {
                val ch = src[pos++]
                when (ch) {
                    '"' -> return sb.toString()
                    '\\' -> {
                        if (pos >= src.length) return null
                        when (src[pos++]) {
                            '"' -> sb.append('"')
                            '\\' -> sb.append('\\')
                            '/' -> sb.append('/')
                            'b' -> sb.append('\b')
                            'f' -> sb.append('\u000C')
                            'n' -> sb.append('\n')
                            'r' -> sb.append('\r')
                            't' -> sb.append('\t')
                            'u' -> {
                                if (pos + 4 > src.length) return null
                                val code = src.substring(pos, pos + 4).toIntOrNull(16) ?: return null
                                sb.append(code.toChar())
                                pos += 4
                            }
                            else -> return null
                        }
                    }
                    else -> sb.append(ch)
                }
            }
            return null
        }

        private fun parseLiteral(literal: String, result: Any?): Any? {
            check(src.startsWith(literal, pos)) { "Bad literal" }
            pos += literal.length
            return result
        }

        private fun parseNumber(): Number {
            val start = pos
            if (src[pos] == '-') pos++
            while (pos < src.length && src[pos] in '0'..'9') pos++
            var isFloat = false
            if (pos < src.length && src[pos] == '.') {
                isFloat = true
                pos++
                while (pos < src.length && src[pos] in '0'..'9') pos++
            }
            if (pos < src.length && (src[pos] == 'e' || src[pos] == 'E')) {
                isFloat = true
                pos++
                if (pos < src.length && (src[pos] == '+' || src[pos] == '-')) pos++
                while (pos < src.length && src[pos] in '0'..'9') pos++
            }
            val raw = src.substring(start, pos)
            return if (isFloat) {
                raw.toDoubleOrNull() ?: error("Bad double: $raw")
            } else {
                raw.toLongOrNull() ?: error("Bad long: $raw")
            }
        }
    }
}
