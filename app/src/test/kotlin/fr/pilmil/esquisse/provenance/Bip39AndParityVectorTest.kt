package fr.pilmil.esquisse.provenance

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.text.Normalizer

class Bip39AndParityVectorTest {

    private fun assetsBip39Dir(): File {
        val candidates = listOf(
            File("src/main/assets/bip39"),
            File("app/src/main/assets/bip39"),
        )
        return candidates.firstOrNull { it.isDirectory }
            ?: error("Dossier assets/bip39 introuvable depuis ${File(".").absolutePath}")
    }

    @Test
    fun allNineWordlistsHave2048WordsRoundTripAndDeriveSameP256Key() {
        val wordLists = AtelierMasterKey.loadAllWordLists(assetsBip39Dir())
        assertEquals(9, wordLists.size)

        val entropy = EcDsaEncoding.hexDecodeOrNull("000102030405060708090a0b0c0d0e0f")!!
        val expectedKey = AtelierMasterKey.deriveP256KeyPair(entropy)

        for (lang in Bip39Language.entries) {
            val list = wordLists[lang]!!
            assertEquals("Langue ${lang.code} doit avoir 2048 mots", 2048, list.size)

            val words = AtelierMasterKey.encode12(entropy, lang, list)
            assertEquals(12, words.size)

            val phrase = if (lang == Bip39Language.JA) {
                words.joinToString("\u3000")
            } else {
                words.joinToString(" ")
            }
            val decoded = AtelierMasterKey.decode12(phrase, lang, list)
            assertTrue("Décodage échoué pour ${lang.code}", decoded is Bip39DecodeResult.Valid)
            val valid = decoded as Bip39DecodeResult.Valid
            assertArrayEquals("Entropie différente pour ${lang.code}", entropy, valid.entropy)

            val derivedFromDecoded = AtelierMasterKey.deriveP256KeyPair(valid.entropy)
            assertEquals(expectedKey.fingerprintSha256, derivedFromDecoded.fingerprintSha256)
            assertEquals(expectedKey.shortId, derivedFromDecoded.shortId)
            assertArrayEquals(expectedKey.spkiBytes, derivedFromDecoded.spkiBytes)

            // Rejet de somme de contrôle invalide
            val tampered = words.toMutableList().apply {
                this[0] = if (this[0] == list[0]) list[1] else list[0]
            }
            assertTrue(
                "Checksum invalide non rejeté pour ${lang.code}",
                AtelierMasterKey.decode12(tampered.joinToString(" "), lang, list) is Bip39DecodeResult.BadChecksum,
            )
        }
    }

    @Test
    fun inputNormalizationHandlesAccentsCaseAndIdeographicSpaces() {
        val wordLists = AtelierMasterKey.loadAllWordLists(assetsBip39Dir())
        val entropy = ByteArray(16) { (it * 19 + 3).toByte() }

        // Français : majuscules + suppression d'accents sur saisie
        val frWords = AtelierMasterKey.encode12(entropy, Bip39Language.FR, wordLists[Bip39Language.FR]!!)
        val strippedUpperFr = frWords.joinToString("   ") { word ->
            val nfkd = Normalizer.normalize(word, Normalizer.Form.NFKD)
            Regex("\\p{M}+").replace(nfkd, "").uppercase()
        }
        val frDecoded = AtelierMasterKey.decode12(strippedUpperFr, Bip39Language.FR, wordLists[Bip39Language.FR]!!)
        assertTrue(frDecoded is Bip39DecodeResult.Valid)
        assertArrayEquals(entropy, (frDecoded as Bip39DecodeResult.Valid).entropy)

        // Japonais : espace idéographique \u3000 + NFC (converti en NFKD pour correspondre à ja.txt)
        val jaWords = AtelierMasterKey.encode12(entropy, Bip39Language.JA, wordLists[Bip39Language.JA]!!)
        val jaNfcPhrase = jaWords.joinToString("\u3000") { Normalizer.normalize(it, Normalizer.Form.NFC) }
        val jaDecoded = AtelierMasterKey.detectAndDecode12(jaNfcPhrase, wordLists)
        assertTrue(jaDecoded is Bip39DecodeResult.Valid)
        assertEquals(Bip39Language.JA, (jaDecoded as Bip39DecodeResult.Valid).language)
        assertArrayEquals(entropy, jaDecoded.entropy)

        // Coréen : NFC (converti en NFKD pour correspondre à ko.txt)
        val koWords = AtelierMasterKey.encode12(entropy, Bip39Language.KO, wordLists[Bip39Language.KO]!!)
        val koNfcPhrase = koWords.joinToString(" ") { Normalizer.normalize(it, Normalizer.Form.NFC) }
        val koDecoded = AtelierMasterKey.detectAndDecode12(koNfcPhrase, wordLists)
        assertTrue(koDecoded is Bip39DecodeResult.Valid)
        assertEquals(Bip39Language.KO, (koDecoded as Bip39DecodeResult.Valid).language)
        assertArrayEquals(entropy, koDecoded.entropy)
    }

    @Test
    fun deterministicP256ParityVectorMatchesAcrossAndroidAndIos() {
        // Vérifie qu'AtelierMasterKey n'utilise aucun fournisseur BouncyCastle (JDK pur).
        val ecProviderName = java.security.KeyFactory.getInstance("EC").provider.name
        assertFalse("Provider EC ne doit pas être BouncyCastle ($ecProviderName)", ecProviderName.equals("BC", ignoreCase = true))
        val masterKeySrc = listOf(
            File("src/main/kotlin/fr/pilmil/esquisse/provenance/AtelierMasterKey.kt"),
            File("app/src/main/kotlin/fr/pilmil/esquisse/provenance/AtelierMasterKey.kt"),
        ).first { it.isFile }.readText()
        assertFalse("AtelierMasterKey ne doit jamais importer org.bouncycastle", masterKeySrc.contains("org.bouncycastle"))

        val wordLists = AtelierMasterKey.loadAllWordLists(assetsBip39Dir())
        val entropy16 = EcDsaEncoding.hexDecodeOrNull("000102030405060708090a0b0c0d0e0f")!!
        val pair = AtelierMasterKey.deriveP256KeyPair(entropy16)
        assertEquals(91, pair.spkiBytes.size)

        val spkiB64 = EcDsaEncoding.base64UrlEncode(pair.spkiBytes)
        val spkiHex = EcDsaEncoding.hexEncode(pair.spkiBytes)
        val phraseEn = AtelierMasterKey.encode12(entropy16, Bip39Language.EN, wordLists[Bip39Language.EN]!!)
            .joinToString(" ")
        val phraseFr = AtelierMasterKey.encode12(entropy16, Bip39Language.FR, wordLists[Bip39Language.FR]!!)
            .joinToString(" ")

        // Affichage explicite pour le rapport de parité Android <-> iOS
        println("PARITY_VECTOR_ENTROPY_HEX=000102030405060708090a0b0c0d0e0f")
        println("PARITY_VECTOR_SPKI_HEX=$spkiHex")
        println("PARITY_VECTOR_SPKI_B64=$spkiB64")
        println("PARITY_VECTOR_MASTER_FP=${pair.fingerprintSha256}")
        println("PARITY_VECTOR_MASTER_SHORT_ID=${pair.shortId}")
        println("PARITY_VECTOR_PHRASE_EN=$phraseEn")
        println("PARITY_VECTOR_PHRASE_FR=$phraseFr")

        // Vérification cohérente signature <-> SPKI
        val msg = "test-parite-p256".toByteArray(Charsets.UTF_8)
        val sig = AtelierMasterKey.signWithMasterKey(pair.privateKey, ProvenanceDomains.DEVICE_CERT, msg)
        assertEquals(64, sig.size)
        assertTrue(AndroidKeystoreSigner.verifyEs256(pair.spkiBytes, sig, ProvenanceDomains.DEVICE_CERT, msg))

        // Contrôle exact du vecteur fixe Android <-> iOS
        assertEquals(
            "3059301306072a8648ce3d020106082a8648ce3d030107034200044019177e1d31e8d2ead8755e20898ee116c2b3c62aa31302e028badead740875226556f7639285ee0e058a52d2ef5601eb8a478a7c6b6e5e639c0d4d62f4bc84",
            spkiHex,
        )
        assertEquals(
            "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEQBkXfh0x6NLq2HVeIImO4RbCs8YqoxMC4Ci63q10CHUiZVb3Y5KF7g4FilLS71YB64pHinxrbl5jnA1NYvS8hA",
            spkiB64,
        )
        assertEquals(
            "4a1eb5b02fed67f40bfd74d04f88648a3fdb6ae86335e916a2c2de09511da0ea",
            pair.fingerprintSha256,
        )
        assertEquals("ESQ-98FB-BC1F-XNKZ", pair.shortId)
        assertEquals(
            "abandon amount liar amount expire adjust cage candy arch gather drum buyer",
            phraseEn,
        )
        assertEquals(
            "abaisser agréable inductif agréable éligible achat bolide boucle amateur exister dérober bloquer",
            Normalizer.normalize(phraseFr, Normalizer.Form.NFC),
        )
        assertEquals(pair.fingerprintSha256, AndroidKeystoreSigner.sha256Hex(pair.spkiBytes))
        assertNotNull(ShortKeyId.fromFingerprintHex(pair.fingerprintSha256))
        assertEquals(ShortKeyId.fromFingerprintHex(pair.fingerprintSha256), pair.shortId)
    }
}
