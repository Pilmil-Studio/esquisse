package fr.pilmil.esquisse.provenance

/**
 * Langues officielles BIP-39 embarquées (9 listes MIT de 2 048 mots).
 * Les langues Esquisse sans liste BIP-39 officielle (`de`, `in`, `nl`, `pl`, `uk`) se replient sur l'anglais.
 */
enum class Bip39Language(
    val code: String,
    val assetFile: String,
    val displayName: String,
) {
    EN("en", "bip39/en.txt", "English"),
    FR("fr", "bip39/fr.txt", "Français"),
    ES("es", "bip39/es.txt", "Español"),
    IT("it", "bip39/it.txt", "Italiano"),
    PT("pt", "bip39/pt.txt", "Português"),
    JA("ja", "bip39/ja.txt", "日本語"),
    KO("ko", "bip39/ko.txt", "한국어"),
    ZH_HANS("zh_hans", "bip39/zh_hans.txt", "简体中文"),
    ZH_HANT("zh_hant", "bip39/zh_hant.txt", "繁體中文"),
    ;

    companion object {
        fun forLocaleTag(tag: String?): Bip39Language {
            val lower = tag?.trim()?.lowercase()?.replace('_', '-') ?: return EN
            return when {
                lower.startsWith("fr") -> FR
                lower.startsWith("es") -> ES
                lower.startsWith("it") -> IT
                lower.startsWith("pt") -> PT
                lower.startsWith("ja") -> JA
                lower.startsWith("ko") -> KO
                lower.contains("hant") || lower.startsWith("zh-tw") || lower.startsWith("zh-hk") -> ZH_HANT
                lower.startsWith("zh") -> ZH_HANS
                else -> EN
            }
        }
    }
}

sealed class Bip39DecodeResult {
    data class Valid(
        val entropy: ByteArray,
        val language: Bip39Language,
        val normalizedWords: List<String>,
    ) : Bip39DecodeResult() {
        override fun equals(other: Any?): Boolean =
            this === other ||
                (other is Valid && entropy.contentEquals(other.entropy) &&
                    language == other.language && normalizedWords == other.normalizedWords)

        override fun hashCode(): Int =
            31 * (31 * entropy.contentHashCode() + language.hashCode()) + normalizedWords.hashCode()
    }

    data class InvalidWordCount(val count: Int) : Bip39DecodeResult()
    data class UnknownWord(val index: Int, val word: String) : Bip39DecodeResult()
    data object BadChecksum : Bip39DecodeResult()
}

/**
 * Encodeur / décodeur BIP-39 pur Kotlin pour phrases de reprise de **12 mots** (128 bits d'entropie + 4 bits
 * de contrôle SHA-256). Les listes officielles (2 048 mots) sont fournies par la plateforme.
 */
object Bip39Mnemonic {
    const val WORDLIST_SIZE = 2048
    const val ENTROPY_BYTES_12 = 16
    const val WORD_COUNT_12 = 12
    private const val BITS_PER_WORD = 11
    private const val CHECKSUM_BITS_12 = 4

    fun splitWords(rawPhrase: String): List<String> =
        rawPhrase.trim()
            .replace('\u3000', ' ') // espace idéographique japonaise
            .split(Regex("\\s+"))
            .filter { it.isNotEmpty() }

    fun encode12(
        entropy16: ByteArray,
        wordList: List<String>,
        sha256: (ByteArray) -> ByteArray,
    ): List<String> {
        require(entropy16.size == ENTROPY_BYTES_12) { "Entropie 128 bits (16 octets) attendue" }
        require(wordList.size == WORDLIST_SIZE) { "Liste BIP-39 de 2 048 mots attendue" }
        val hash = sha256(entropy16)
        val checksumNibble = (hash[0].toInt() and 0xf0) ushr 4

        val totalBits = ENTROPY_BYTES_12 * 8 + CHECKSUM_BITS_12 // 132 = 12 * 11
        val bits = IntArray(totalBits)
        var pos = 0
        for (b in entropy16) {
            val v = b.toInt() and 0xff
            for (bit in 7 downTo 0) bits[pos++] = (v ushr bit) and 1
        }
        for (bit in 3 downTo 0) bits[pos++] = (checksumNibble ushr bit) and 1

        val words = ArrayList<String>(WORD_COUNT_12)
        for (w in 0 until WORD_COUNT_12) {
            var idx = 0
            for (k in 0 until BITS_PER_WORD) {
                idx = (idx shl 1) or bits[w * BITS_PER_WORD + k]
            }
            words.add(wordList[idx])
        }
        return words
    }

    fun decode12(
        rawPhrase: String,
        language: Bip39Language,
        wordList: List<String>,
        sha256: (ByteArray) -> ByteArray,
        normalizeWord: (String) -> String = { it.trim().lowercase() },
    ): Bip39DecodeResult {
        require(wordList.size == WORDLIST_SIZE) { "Liste BIP-39 de 2 048 mots attendue" }
        val parts = splitWords(rawPhrase)
        if (parts.size != WORD_COUNT_12) return Bip39DecodeResult.InvalidWordCount(parts.size)

        val indexMap = HashMap<String, Int>(WORDLIST_SIZE * 2)
        for (i in wordList.indices) {
            indexMap[normalizeWord(wordList[i])] = i
        }

        val indices = IntArray(WORD_COUNT_12)
        val canonical = ArrayList<String>(WORD_COUNT_12)
        for (i in 0 until WORD_COUNT_12) {
            val norm = normalizeWord(parts[i])
            val idx = indexMap[norm] ?: return Bip39DecodeResult.UnknownWord(i, parts[i])
            indices[i] = idx
            canonical.add(wordList[idx])
        }

        val totalBits = WORD_COUNT_12 * BITS_PER_WORD // 132
        val bits = IntArray(totalBits)
        var pos = 0
        for (idx in indices) {
            for (k in BITS_PER_WORD - 1 downTo 0) {
                bits[pos++] = (idx ushr k) and 1
            }
        }

        val entropy = ByteArray(ENTROPY_BYTES_12)
        for (b in 0 until ENTROPY_BYTES_12) {
            var v = 0
            for (k in 0..7) v = (v shl 1) or bits[b * 8 + k]
            entropy[b] = v.toByte()
        }
        var providedChecksum = 0
        for (k in 0 until CHECKSUM_BITS_12) {
            providedChecksum = (providedChecksum shl 1) or bits[ENTROPY_BYTES_12 * 8 + k]
        }
        val expectedChecksum = (sha256(entropy)[0].toInt() and 0xf0) ushr 4
        if (providedChecksum != expectedChecksum) {
            entropy.fill(0)
            return Bip39DecodeResult.BadChecksum
        }
        return Bip39DecodeResult.Valid(entropy, language, canonical)
    }

    /** Détecte automatiquement la langue BIP-39 correspondant à une phrase de 12 mots valide. */
    fun detectAndDecode12(
        rawPhrase: String,
        wordLists: Map<Bip39Language, List<String>>,
        preferredOrder: List<Bip39Language> = Bip39Language.entries,
        sha256: (ByteArray) -> ByteArray,
        normalizeWord: (String) -> String = { it.trim().lowercase() },
    ): Bip39DecodeResult {
        val parts = splitWords(rawPhrase)
        if (parts.size != WORD_COUNT_12) return Bip39DecodeResult.InvalidWordCount(parts.size)

        var firstChecksumFail: Bip39DecodeResult? = null
        var firstFallback: Bip39DecodeResult? = null
        for (lang in preferredOrder) {
            val list = wordLists[lang] ?: continue
            when (val r = decode12(rawPhrase, lang, list, sha256, normalizeWord)) {
                is Bip39DecodeResult.Valid -> return r
                is Bip39DecodeResult.BadChecksum -> if (firstChecksumFail == null) firstChecksumFail = r
                else -> if (firstFallback == null) firstFallback = r
            }
        }
        return firstChecksumFail ?: firstFallback ?: Bip39DecodeResult.UnknownWord(0, parts[0])
    }
}
