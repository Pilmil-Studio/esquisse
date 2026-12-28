package fr.pilmil.esquisse.provenance

import android.content.Context
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.SimpleJson
import java.io.File
import java.io.InputStream
import java.math.BigInteger
import java.security.AlgorithmParameters
import java.security.KeyFactory
import java.security.PrivateKey
import java.security.PublicKey
import java.security.SecureRandom
import java.security.Signature
import java.security.spec.ECGenParameterSpec
import java.security.spec.ECParameterSpec
import java.security.spec.ECPrivateKeySpec
import java.security.spec.X509EncodedKeySpec
import java.text.Normalizer
import java.util.Locale
import javax.crypto.Mac
import javax.crypto.spec.SecretKeySpec

data class DerivedP256KeyPair(
    val spkiBytes: ByteArray,
    val fingerprintSha256: String,
    val shortId: String,
    val privateKey: PrivateKey,
    val publicKey: PublicKey,
) {
    override fun equals(other: Any?): Boolean =
        this === other || (other is DerivedP256KeyPair &&
            spkiBytes.contentEquals(other.spkiBytes) &&
            fingerprintSha256 == other.fingerprintSha256 &&
            shortId == other.shortId)

    override fun hashCode(): Int = 31 * spkiBytes.contentHashCode() + fingerprintSha256.hashCode()
}

data class KnownDeviceEntry(
    val deviceFingerprintSha256: String,
    val deviceShortId: String,
    val devicePublicKeySpkiB64: String,
    val deviceBacking: ProvenanceKeyBacking,
    val addedUtc: String,
    val deviceSealCert: DeviceSealCertificate,
)

data class RevokedDeviceEntry(
    val deviceFingerprintSha256: String,
    val payloadUtf8B64: String,
    val sigB64: String,
    val revokedUtc: String,
    val reason: String,
)

data class AtelierIdentity(
    val artistName: String,
    val wordlistLang: Bip39Language,
    val masterPublicKeySpkiB64: String,
    val masterFingerprintSha256: String,
    val masterShortId: String,
    val deviceSealCert: DeviceSealCertificate,
    val knownDevices: List<KnownDeviceEntry>,
    val revokedDevices: List<RevokedDeviceEntry>,
    val createdUtc: String,
)

data class CreatedAtelierIdentity(
    val identity: AtelierIdentity,
    val mnemonicWords: List<String>,
)

/**
 * Gestionnaire de la Clé d'atelier à 2 niveaux (phrase BIP-39 12 mots -> clé maître P-256
 * déterministe -> certificat signé `DeviceSealCertificate` pour la clé matérielle locale).
 *
 * L'entropie et la clé privée maître ne sont jamais persistées sur disque : `artist_identity.json`
 * ne conserve que des métadonnées publiques et des certificats signés.
 */
class AtelierMasterKey(
    private val identityFile: File,
    private val wordListProvider: (Bip39Language) -> List<String>,
    private val secureRandom: SecureRandom = SecureRandom(),
    private val clockUtc: () -> String = { AndroidKeystoreSigner.currentUtcIso() },
) {
    constructor(
        context: Context,
        secureRandom: SecureRandom = SecureRandom(),
        clockUtc: () -> String = { AndroidKeystoreSigner.currentUtcIso() },
    ) : this(
        identityFile = File(File(context.filesDir, PROVENANCE_DIR), IDENTITY_FILE),
        wordListProvider = { lang ->
            context.assets.open(lang.assetFile).use { loadWordList(it) }
        },
        secureRandom = secureRandom,
        clockUtc = clockUtc,
    )

    constructor(
        identityFile: File,
        wordLists: Map<Bip39Language, List<String>>,
        secureRandom: SecureRandom = SecureRandom(),
        clockUtc: () -> String = { AndroidKeystoreSigner.currentUtcIso() },
    ) : this(
        identityFile = identityFile,
        wordListProvider = { lang ->
            wordLists[lang] ?: error("Liste BIP-39 absente pour ${lang.code}")
        },
        secureRandom = secureRandom,
        clockUtc = clockUtc,
    )

    fun loadWordList(language: Bip39Language): List<String> = wordListProvider(language)

    fun loadIdentity(): AtelierIdentity? {
        if (!identityFile.isFile) return null
        val text = runCatching { identityFile.readText(Charsets.UTF_8) }.getOrNull() ?: return null
        return parseIdentityJson(text)
    }

    fun createNewIdentity(
        artistName: String,
        language: Bip39Language,
        deviceSigner: ProvenanceSigner,
        createdUtc: String = clockUtc(),
    ): CreatedAtelierIdentity {
        val wordList = wordListProvider(language)
        val entropy16 = ByteArray(Bip39Mnemonic.ENTROPY_BYTES_12)
        secureRandom.nextBytes(entropy16)
        return try {
            val words = encode12(entropy16, language, wordList)
            val identity = buildAndPersistIdentity(
                entropy16 = entropy16,
                artistName = artistName,
                language = language,
                deviceSigner = deviceSigner,
                createdUtc = createdUtc,
                existingIdentity = null,
            )
            CreatedAtelierIdentity(identity = identity, mnemonicWords = words)
        } finally {
            entropy16.fill(0)
        }
    }

    /**
     * Restaure (ou ré-attache) la Clé d'atelier depuis [entropy16] (16 octets), certifie la clé
     * matérielle de cet appareil (`deviceSigner`) et efface [entropy16] dans `finally`.
     */
    fun restoreFromEntropy(
        entropy16: ByteArray,
        artistName: String,
        language: Bip39Language,
        deviceSigner: ProvenanceSigner,
        createdUtc: String = clockUtc(),
    ): AtelierIdentity {
        require(entropy16.size == Bip39Mnemonic.ENTROPY_BYTES_12) {
            "Entropie 128 bits (16 octets) attendue"
        }
        return try {
            val existing = loadIdentity()
            buildAndPersistIdentity(
                entropy16 = entropy16,
                artistName = artistName,
                language = language,
                deviceSigner = deviceSigner,
                createdUtc = existing?.createdUtc?.ifBlank { createdUtc } ?: createdUtc,
                existingIdentity = existing,
            )
        } finally {
            entropy16.fill(0)
        }
    }

    /**
     * Restaure la Clé d'atelier à partir d'une phrase BIP-39 de 12 mots.
     */
    fun restoreFromMnemonic(
        rawPhrase: String,
        artistName: String,
        language: Bip39Language? = null,
        deviceSigner: ProvenanceSigner,
        createdUtc: String = clockUtc(),
    ): Result<AtelierIdentity> {
        val decodeResult = if (language != null) {
            val list = wordListProvider(language)
            decode12(rawPhrase, language, list)
        } else {
            val allLists = Bip39Language.entries.associateWith { wordListProvider(it) }
            detectAndDecode12(rawPhrase, allLists)
        }
        return when (decodeResult) {
            is Bip39DecodeResult.Valid -> {
                val identity = restoreFromEntropy(
                    entropy16 = decodeResult.entropy,
                    artistName = artistName,
                    language = decodeResult.language,
                    deviceSigner = deviceSigner,
                    createdUtc = createdUtc,
                )
                Result.success(identity)
            }
            is Bip39DecodeResult.InvalidWordCount ->
                Result.failure(IllegalArgumentException("Phrase de 12 mots attendue (${decodeResult.count} reçus)"))
            is Bip39DecodeResult.UnknownWord ->
                Result.failure(IllegalArgumentException("Mot BIP-39 inconnu à la position ${decodeResult.index + 1}"))
            Bip39DecodeResult.BadChecksum ->
                Result.failure(IllegalArgumentException("Somme de contrôle BIP-39 invalide"))
        }
    }

    fun updateArtistName(newName: String): AtelierIdentity {
        val current = loadIdentity()
            ?: error("Aucune Clé d'atelier configurée")
        val updated = current.copy(artistName = newName.trim())
        persistIdentity(updated)
        return updated
    }

    fun buildArtistIdentityProof(): ArtistIdentityProof? {
        val id = loadIdentity() ?: return null
        return ArtistIdentityProof(
            masterPublicKeySpkiB64 = id.masterPublicKeySpkiB64,
            masterFingerprintSha256 = id.masterFingerprintSha256,
            masterShortId = id.masterShortId,
            deviceSealCert = id.deviceSealCert,
        )
    }

    fun buildPublicKeyCard(): ProvenanceKeyCard? {
        val id = loadIdentity() ?: return null
        return ProvenanceKeyCard(
            schema = "fr.pilmil.esquisse.key.v1",
            artistName = id.artistName,
            publicKeySpkiB64 = id.masterPublicKeySpkiB64,
            keyFingerprintSha256 = id.masterFingerprintSha256,
            shortId = id.masterShortId,
            keyBacking = ProvenanceKeyBacking.SOFTWARE,
            createdUtc = id.createdUtc,
            revoked = false,
        )
    }

    /**
     * Sérialise la fiche `.esqkey.json` publique complète de la Clé d'atelier, incluant
     * `revoked_devices` si des appareils perdus ont été révoqués.
     */
    fun buildPublicKeyCardJson(pretty: Boolean = true): String? {
        val id = loadIdentity() ?: return null
        val root = linkedMapOf<String, Any?>(
            "schema" to "fr.pilmil.esquisse.key.v1",
            "artist_name" to id.artistName,
            "public_key_spki_b64" to id.masterPublicKeySpkiB64,
            "key_fingerprint_sha256" to id.masterFingerprintSha256,
            "short_id" to id.masterShortId,
            "key_backing" to ProvenanceKeyBacking.SOFTWARE.wireName,
            "created_utc" to id.createdUtc,
            "revoked" to false,
        )
        if (id.revokedDevices.isNotEmpty()) {
            root["revoked_devices"] = id.revokedDevices.map { r ->
                linkedMapOf<String, Any?>(
                    "device_fingerprint_sha256" to r.deviceFingerprintSha256,
                    "payload_utf8_b64" to r.payloadUtf8B64,
                    "sig_b64" to r.sigB64,
                    "revoked_utc" to r.revokedUtc,
                    "reason" to r.reason,
                )
            }
        }
        return if (pretty) SimpleJson.formatObject(root) else SimpleJson.formatCompactObject(root)
    }

    /**
     * Contenu public du QR code (`ESQKEY1|id=...|fp=...|name=...`).
     * Ne contient JAMAIS les 12 mots secrets ni aucune clé privée.
     */
    fun buildQrPayload(): String? {
        val id = loadIdentity() ?: return null
        return QrKeyPayloadCodec.encode(id.masterFingerprintSha256, id.artistName)
    }

    /**
     * Révoque un ancien appareil perdu/volé en signant un certificat `revoked_devices`
     * avec la clé maître dérivée de [entropy16]. Efface [entropy16] dans `finally`.
     */
    fun revokeLostDevice(
        entropy16: ByteArray,
        lostDeviceFp: String,
        reason: String,
        revokedUtc: String = clockUtc(),
    ): AtelierIdentity {
        require(entropy16.size == Bip39Mnemonic.ENTROPY_BYTES_12) {
            "Entropie 128 bits (16 octets) attendue"
        }
        return try {
            val current = loadIdentity() ?: error("Aucune Clé d'atelier configurée")
            val normalizedLostFp = lostDeviceFp.trim().lowercase(Locale.ROOT)
            val lostBytes = EcDsaEncoding.hexDecodeOrNull(normalizedLostFp)
            require(lostBytes != null && lostBytes.size == 32) {
                "Empreinte SHA-256 d'appareil invalide"
            }

            val derived = deriveP256KeyPair(entropy16)
            require(derived.fingerprintSha256 == current.masterFingerprintSha256) {
                "La phrase secrète ne correspond pas à cette Clé d'atelier"
            }

            val payloadJson = buildRevocationPayloadJson(
                masterFingerprintSha256 = derived.fingerprintSha256,
                revokedDeviceFingerprintSha256 = normalizedLostFp,
                reason = reason.trim(),
                revokedUtc = revokedUtc,
            )
            val payloadBytes = payloadJson.toByteArray(Charsets.UTF_8)
            val sigRaw = signWithMasterKey(derived.privateKey, ProvenanceDomains.KEY_REVOKE, payloadBytes)
            val entry = RevokedDeviceEntry(
                deviceFingerprintSha256 = normalizedLostFp,
                payloadUtf8B64 = EcDsaEncoding.base64UrlEncode(payloadBytes),
                sigB64 = EcDsaEncoding.base64UrlEncode(sigRaw),
                revokedUtc = revokedUtc,
                reason = reason.trim(),
            )
            val nextRevoked = current.revokedDevices
                .filterNot { it.deviceFingerprintSha256 == normalizedLostFp } + entry
            val updated = current.copy(revokedDevices = nextRevoked)
            persistIdentity(updated)
            updated
        } finally {
            entropy16.fill(0)
        }
    }

    private fun buildAndPersistIdentity(
        entropy16: ByteArray,
        artistName: String,
        language: Bip39Language,
        deviceSigner: ProvenanceSigner,
        createdUtc: String,
        existingIdentity: AtelierIdentity?,
    ): AtelierIdentity {
        val derived = deriveP256KeyPair(entropy16)
        val masterSpkiB64 = EcDsaEncoding.base64UrlEncode(derived.spkiBytes)
        val deviceSpki = deviceSigner.ensurePublicKeySpki()
        val deviceFp = AndroidKeystoreSigner.sha256Hex(deviceSpki)
        val deviceShort = ShortKeyId.fromFingerprintHex(deviceFp) ?: deviceSigner.shortKeyId()
        val deviceSpkiB64 = EcDsaEncoding.base64UrlEncode(deviceSpki)
        val issuedUtc = clockUtc()

        val certPayloadJson = buildDeviceCertPayloadJson(
            deviceBacking = deviceSigner.backing.wireName,
            deviceFingerprintSha256 = deviceFp,
            issuedUtc = issuedUtc,
            masterFingerprintSha256 = derived.fingerprintSha256,
        )
        val certPayloadBytes = certPayloadJson.toByteArray(Charsets.UTF_8)
        val certSig = signWithMasterKey(derived.privateKey, ProvenanceDomains.DEVICE_CERT, certPayloadBytes)
        val sealCert = DeviceSealCertificate(
            payloadUtf8B64 = EcDsaEncoding.base64UrlEncode(certPayloadBytes),
            sigB64 = EcDsaEncoding.base64UrlEncode(certSig),
        )

        val currentDevice = KnownDeviceEntry(
            deviceFingerprintSha256 = deviceFp,
            deviceShortId = deviceShort,
            devicePublicKeySpkiB64 = deviceSpkiB64,
            deviceBacking = deviceSigner.backing,
            addedUtc = issuedUtc,
            deviceSealCert = sealCert,
        )

        val keepExistingHistory = existingIdentity != null &&
            existingIdentity.masterFingerprintSha256 == derived.fingerprintSha256
        val priorDevices = if (keepExistingHistory) existingIdentity!!.knownDevices else emptyList()
        val priorRevoked = if (keepExistingHistory) existingIdentity!!.revokedDevices else emptyList()
        val knownDevices = priorDevices.filterNot { it.deviceFingerprintSha256 == deviceFp } + currentDevice

        val identity = AtelierIdentity(
            artistName = artistName.trim(),
            wordlistLang = language,
            masterPublicKeySpkiB64 = masterSpkiB64,
            masterFingerprintSha256 = derived.fingerprintSha256,
            masterShortId = derived.shortId,
            deviceSealCert = sealCert,
            knownDevices = knownDevices,
            revokedDevices = priorRevoked,
            createdUtc = createdUtc,
        )
        persistIdentity(identity)
        return identity
    }

    private fun persistIdentity(identity: AtelierIdentity) {
        val root = linkedMapOf<String, Any?>(
            "schema" to IDENTITY_SCHEMA,
            "artist_name" to identity.artistName,
            "wordlist_lang" to identity.wordlistLang.code,
            "master_public_key_spki_b64" to identity.masterPublicKeySpkiB64,
            "master_fingerprint_sha256" to identity.masterFingerprintSha256,
            "master_short_id" to identity.masterShortId,
            "device_seal_cert" to linkedMapOf<String, Any?>(
                "payload_utf8_b64" to identity.deviceSealCert.payloadUtf8B64,
                "sig_b64" to identity.deviceSealCert.sigB64,
            ),
            "known_devices" to identity.knownDevices.map { d ->
                linkedMapOf<String, Any?>(
                    "device_fingerprint_sha256" to d.deviceFingerprintSha256,
                    "device_short_id" to d.deviceShortId,
                    "device_public_key_spki_b64" to d.devicePublicKeySpkiB64,
                    "device_backing" to d.deviceBacking.wireName,
                    "added_utc" to d.addedUtc,
                    "device_seal_cert" to linkedMapOf<String, Any?>(
                        "payload_utf8_b64" to d.deviceSealCert.payloadUtf8B64,
                        "sig_b64" to d.deviceSealCert.sigB64,
                    ),
                )
            },
            "revoked_devices" to identity.revokedDevices.map { r ->
                linkedMapOf<String, Any?>(
                    "device_fingerprint_sha256" to r.deviceFingerprintSha256,
                    "payload_utf8_b64" to r.payloadUtf8B64,
                    "sig_b64" to r.sigB64,
                    "revoked_utc" to r.revokedUtc,
                    "reason" to r.reason,
                )
            },
            "created_utc" to identity.createdUtc,
        )
        LibraryRepository.atomicWriteBytes(
            identityFile,
            SimpleJson.formatObject(root).toByteArray(Charsets.UTF_8),
        )
    }

    @Suppress("UNCHECKED_CAST")
    private fun parseIdentityJson(json: String): AtelierIdentity? {
        val root = SimpleJson.parseObjectOrNull(json) ?: return null
        val masterSpkiB64 = root["master_public_key_spki_b64"] as? String ?: return null
        val masterFp = (root["master_fingerprint_sha256"] as? String)?.lowercase(Locale.ROOT) ?: return null
        val masterShort = (root["master_short_id"] as? String)
            ?: ShortKeyId.fromFingerprintHex(masterFp)
            ?: return null
        val certMap = root["device_seal_cert"] as? Map<String, Any?> ?: return null
        val certPayload = certMap["payload_utf8_b64"] as? String ?: return null
        val certSig = certMap["sig_b64"] as? String ?: return null
        val langCode = root["wordlist_lang"] as? String
        val lang = Bip39Language.entries.firstOrNull { it.code == langCode } ?: Bip39Language.EN

        val knownDevices = (root["known_devices"] as? List<*>).orEmpty().mapNotNull { raw ->
            val m = raw as? Map<String, Any?> ?: return@mapNotNull null
            val fp = (m["device_fingerprint_sha256"] as? String)?.lowercase(Locale.ROOT) ?: return@mapNotNull null
            val short = (m["device_short_id"] as? String) ?: ShortKeyId.fromFingerprintHex(fp) ?: return@mapNotNull null
            val spki = (m["device_public_key_spki_b64"] as? String) ?: ""
            val backing = ProvenanceKeyBacking.fromWire(m["device_backing"] as? String)
            val addedUtc = (m["added_utc"] as? String) ?: ""
            val cMap = m["device_seal_cert"] as? Map<String, Any?> ?: return@mapNotNull null
            val cp = cMap["payload_utf8_b64"] as? String ?: return@mapNotNull null
            val cs = cMap["sig_b64"] as? String ?: return@mapNotNull null
            KnownDeviceEntry(fp, short, spki, backing, addedUtc, DeviceSealCertificate(cp, cs))
        }

        val revokedDevices = (root["revoked_devices"] as? List<*>).orEmpty().mapNotNull { raw ->
            val m = raw as? Map<String, Any?> ?: return@mapNotNull null
            val fp = (m["device_fingerprint_sha256"] as? String)?.lowercase(Locale.ROOT) ?: return@mapNotNull null
            val payload = m["payload_utf8_b64"] as? String ?: return@mapNotNull null
            val sig = m["sig_b64"] as? String ?: return@mapNotNull null
            val revokedUtc = (m["revoked_utc"] as? String) ?: ""
            val reason = (m["reason"] as? String) ?: ""
            RevokedDeviceEntry(fp, payload, sig, revokedUtc, reason)
        }

        return AtelierIdentity(
            artistName = (root["artist_name"] as? String) ?: "",
            wordlistLang = lang,
            masterPublicKeySpkiB64 = masterSpkiB64,
            masterFingerprintSha256 = masterFp,
            masterShortId = masterShort,
            deviceSealCert = DeviceSealCertificate(certPayload, certSig),
            knownDevices = knownDevices,
            revokedDevices = revokedDevices,
            createdUtc = (root["created_utc"] as? String) ?: "",
        )
    }

    companion object {
        const val PROVENANCE_DIR = "provenance"
        const val IDENTITY_FILE = "artist_identity.json"
        private const val IDENTITY_SCHEMA = "fr.pilmil.esquisse.atelier-identity.v1"

        private val COMBINING_MARKS_REGEX = Regex("\\p{M}+")

        // Paramètres exacts de la courbe NIST P-256 (secp256r1).
        private val P256_P = BigInteger("FFFFFFFF00000001000000000000000000000000FFFFFFFFFFFFFFFFFFFFFFFF", 16)
        private val P256_A = BigInteger("FFFFFFFF00000001000000000000000000000000FFFFFFFFFFFFFFFFFFFFFFFC", 16)
        private val P256_B = BigInteger("5AC635D8AA3A93E7B3EBBD55769886BC651D06B0CC53B0F63BCE3C3E27D2604B", 16)
        private val P256_GX = BigInteger("6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296", 16)
        private val P256_GY = BigInteger("4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5", 16)
        private val P256_N = BigInteger("FFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551", 16)

        // En-tête ASN.1 DER SPKI P-256 fixe (26 octets) : SEQUENCE(89) -> AlgorithmIdentifier(id-ecPublicKey, secp256r1) -> BIT STRING(66, 0 unused).
        private val P256_SPKI_HEADER = byteArrayOf(
            0x30, 0x59, 0x30, 0x13,
            0x06, 0x07, 0x2A, 0x86.toByte(), 0x48, 0xCE.toByte(), 0x3D, 0x02, 0x01,
            0x06, 0x08, 0x2A, 0x86.toByte(), 0x48, 0xCE.toByte(), 0x3D, 0x03, 0x01, 0x07,
            0x03, 0x42, 0x00,
        )

        private val P256_EC_SPEC: ECParameterSpec by lazy {
            val params = AlgorithmParameters.getInstance("EC")
            params.init(ECGenParameterSpec("secp256r1"))
            params.getParameterSpec(ECParameterSpec::class.java)
        }

        private data class AffinePoint(val x: BigInteger, val y: BigInteger)

        fun loadWordList(inputStream: InputStream): List<String> {
            val words = inputStream.bufferedReader(Charsets.UTF_8)
                .lineSequence()
                .map { it.trim() }
                .filter { it.isNotEmpty() }
                .toList()
            require(words.size == Bip39Mnemonic.WORDLIST_SIZE) {
                "Liste BIP-39 invalide : ${words.size} mots (attendu ${Bip39Mnemonic.WORDLIST_SIZE})"
            }
            return words
        }

        fun loadAllWordLists(context: Context): Map<Bip39Language, List<String>> =
            Bip39Language.entries.associateWith { lang ->
                context.assets.open(lang.assetFile).use { loadWordList(it) }
            }

        fun loadAllWordLists(assetsBip39Dir: File): Map<Bip39Language, List<String>> =
            Bip39Language.entries.associateWith { lang ->
                val fileName = lang.assetFile.substringAfterLast('/')
                File(assetsBip39Dir, fileName).inputStream().use { loadWordList(it) }
            }

        fun loadWordLists(streams: Map<Bip39Language, InputStream>): Map<Bip39Language, List<String>> =
            streams.mapValues { (_, stream) -> stream.use { loadWordList(it) } }

        fun normalizeWord(language: Bip39Language, raw: String): String {
            val nfkd = Normalizer.normalize(raw.trim(), Normalizer.Form.NFKD).lowercase(Locale.ROOT)
            return when (language) {
                Bip39Language.EN,
                Bip39Language.FR,
                Bip39Language.ES,
                Bip39Language.IT,
                Bip39Language.PT -> COMBINING_MARKS_REGEX.replace(nfkd, "")
                Bip39Language.JA,
                Bip39Language.KO,
                Bip39Language.ZH_HANS,
                Bip39Language.ZH_HANT -> nfkd
            }
        }

        fun encode12(
            entropy16: ByteArray,
            @Suppress("UNUSED_PARAMETER") language: Bip39Language,
            wordList: List<String>,
        ): List<String> = Bip39Mnemonic.encode12(
            entropy16 = entropy16,
            wordList = wordList,
            sha256 = AndroidKeystoreSigner::sha256,
        )

        fun decode12(
            rawPhrase: String,
            language: Bip39Language,
            wordList: List<String>,
        ): Bip39DecodeResult = Bip39Mnemonic.decode12(
            rawPhrase = rawPhrase,
            language = language,
            wordList = wordList,
            sha256 = AndroidKeystoreSigner::sha256,
            normalizeWord = { normalizeWord(language, it) },
        )

        fun detectAndDecode12(
            rawPhrase: String,
            wordLists: Map<Bip39Language, List<String>>,
            preferredOrder: List<Bip39Language> = Bip39Language.entries,
        ): Bip39DecodeResult {
            val parts = Bip39Mnemonic.splitWords(rawPhrase)
            if (parts.size != Bip39Mnemonic.WORD_COUNT_12) {
                return Bip39DecodeResult.InvalidWordCount(parts.size)
            }
            var firstChecksumFail: Bip39DecodeResult? = null
            var firstFallback: Bip39DecodeResult? = null
            for (lang in preferredOrder) {
                val list = wordLists[lang] ?: continue
                when (val r = decode12(rawPhrase, lang, list)) {
                    is Bip39DecodeResult.Valid -> return r
                    is Bip39DecodeResult.BadChecksum -> if (firstChecksumFail == null) firstChecksumFail = r
                    else -> if (firstFallback == null) firstFallback = r
                }
            }
            return firstChecksumFail ?: firstFallback ?: Bip39DecodeResult.UnknownWord(0, parts[0])
        }

        /**
         * Dérivation déterministe P-256 (Android ↔ iOS) depuis 16 octets d'entropie brute :
         * - `PRK = HMAC-SHA256("ESQUISSE-ATELIER-KEY-V1\0", entropy16)`
         * - `counter = 1..255` : `cand = HMAC-SHA256(PRK, "P256-PRIV-V1\0" || byte(counter))`
         * - premier `1 <= d < n` retenu, `Q = d * G`, SPKI DER 91 octets.
         * Efface `PRK` et `cand` dans `finally`.
         */
        fun deriveP256KeyPair(entropy16: ByteArray): DerivedP256KeyPair {
            require(entropy16.size == Bip39Mnemonic.ENTROPY_BYTES_12) {
                "Entropie 128 bits (16 octets) attendue"
            }
            val prk = hmacSha256(ProvenanceDomains.ATELIER_KEY, entropy16)
            val candInput = ByteArray(ProvenanceDomains.P256_PRIV.size + 1)
            ProvenanceDomains.P256_PRIV.copyInto(candInput)
            val cand = ByteArray(32)
            try {
                var scalar: BigInteger? = null
                for (counter in 1..255) {
                    candInput[candInput.lastIndex] = counter.toByte()
                    val digest = hmacSha256(prk, candInput)
                    digest.copyInto(cand)
                    digest.fill(0)
                    val d = BigInteger(1, cand)
                    if (d >= BigInteger.ONE && d < P256_N) {
                        scalar = d
                        break
                    }
                }
                val d = scalar ?: error("Aucun scalaire P-256 valide trouvé (1..255)")
                val q = scalarMultiplyG(d)
                val spkiBytes = encodeP256Spki(q.x, q.y)
                val keyFactory = KeyFactory.getInstance("EC")
                val privKey = keyFactory.generatePrivate(ECPrivateKeySpec(d, P256_EC_SPEC))
                val pubKey = keyFactory.generatePublic(X509EncodedKeySpec(spkiBytes))
                val fp = AndroidKeystoreSigner.sha256Hex(spkiBytes)
                val shortId = ShortKeyId.fromFingerprintHex(fp) ?: error("ID court invalide")
                return DerivedP256KeyPair(
                    spkiBytes = spkiBytes,
                    fingerprintSha256 = fp,
                    shortId = shortId,
                    privateKey = privKey,
                    publicKey = pubKey,
                )
            } finally {
                prk.fill(0)
                cand.fill(0)
                candInput.fill(0)
            }
        }

        fun signWithMasterKey(
            privateKey: PrivateKey,
            domainPrefixWithNul: ByteArray,
            payload: ByteArray,
        ): ByteArray {
            val derSig = Signature.getInstance("SHA256withECDSA").run {
                initSign(privateKey)
                update(domainPrefixWithNul)
                update(payload)
                sign()
            }
            return EcDsaEncoding.derToP1363OrNull(derSig)
                ?: error("Signature ECDSA P-256 DER invalide")
        }

        fun buildDeviceCertPayloadJson(
            deviceBacking: String,
            deviceFingerprintSha256: String,
            issuedUtc: String,
            masterFingerprintSha256: String,
        ): String = SimpleJson.formatCompactObject(
            linkedMapOf(
                "device_backing" to deviceBacking,
                "device_fingerprint_sha256" to deviceFingerprintSha256.lowercase(Locale.ROOT),
                "issued_utc" to issuedUtc,
                "master_fingerprint_sha256" to masterFingerprintSha256.lowercase(Locale.ROOT),
                "version" to 1,
            ),
        )

        fun buildRevocationPayloadJson(
            masterFingerprintSha256: String,
            revokedDeviceFingerprintSha256: String,
            reason: String,
            revokedUtc: String,
        ): String = SimpleJson.formatCompactObject(
            linkedMapOf(
                "master_fingerprint_sha256" to masterFingerprintSha256.lowercase(Locale.ROOT),
                "reason" to reason,
                "revoked_device_fingerprint_sha256" to revokedDeviceFingerprintSha256.lowercase(Locale.ROOT),
                "revoked_utc" to revokedUtc,
                "version" to 1,
            ),
        )

        private fun hmacSha256(key: ByteArray, data: ByteArray): ByteArray {
            val mac = Mac.getInstance("HmacSHA256")
            mac.init(SecretKeySpec(key, "HmacSHA256"))
            return mac.doFinal(data)
        }

        private fun encodeP256Spki(x: BigInteger, y: BigInteger): ByteArray {
            val out = ByteArray(P256_SPKI_HEADER.size + 1 + 32 + 32)
            P256_SPKI_HEADER.copyInto(out, 0)
            out[P256_SPKI_HEADER.size] = 0x04
            writeFixedUnsigned32(x, out, P256_SPKI_HEADER.size + 1)
            writeFixedUnsigned32(y, out, P256_SPKI_HEADER.size + 1 + 32)
            return out
        }

        private fun writeFixedUnsigned32(value: BigInteger, dst: ByteArray, offset: Int) {
            val raw = value.toByteArray()
            val srcStart = if (raw.size > 32 && raw[0] == 0.toByte()) raw.size - 32 else 0
            val copyLen = minOf(32, raw.size - srcStart)
            val dstStart = offset + (32 - copyLen)
            raw.copyInto(dst, dstStart, srcStart, srcStart + copyLen)
        }

        private fun scalarMultiplyG(k: BigInteger): AffinePoint {
            var acc: AffinePoint? = null
            var addend: AffinePoint? = AffinePoint(P256_GX, P256_GY)
            for (bit in 0 until k.bitLength()) {
                if (k.testBit(bit)) {
                    acc = pointAdd(acc, addend)
                }
                addend = pointDouble(addend)
            }
            val q = acc ?: error("Point public nul")
            check(isOnCurve(q)) { "Point dérivé hors courbe secp256r1" }
            return q
        }

        private fun isOnCurve(p: AffinePoint): Boolean {
            val lhs = p.y.modPow(BigInteger.TWO, P256_P)
            val rhs = p.x.modPow(BigInteger.valueOf(3L), P256_P)
                .add(P256_A.multiply(p.x))
                .add(P256_B)
                .mod(P256_P)
            return lhs == rhs
        }

        private fun pointDouble(p: AffinePoint?): AffinePoint? {
            if (p == null || p.y == BigInteger.ZERO) return null
            val threeX2PlusA = BigInteger.valueOf(3L)
                .multiply(p.x.multiply(p.x))
                .add(P256_A)
                .mod(P256_P)
            val twoYInv = p.y.shiftLeft(1).mod(P256_P).modInverse(P256_P)
            val lambda = threeX2PlusA.multiply(twoYInv).mod(P256_P)
            val xr = lambda.multiply(lambda).subtract(p.x.shiftLeft(1)).mod(P256_P)
            val yr = lambda.multiply(p.x.subtract(xr)).subtract(p.y).mod(P256_P)
            return AffinePoint(xr, yr)
        }

        private fun pointAdd(p: AffinePoint?, q: AffinePoint?): AffinePoint? {
            if (p == null) return q
            if (q == null) return p
            if (p.x == q.x) {
                return if (p.y.add(q.y).mod(P256_P) == BigInteger.ZERO) {
                    null
                } else {
                    pointDouble(p)
                }
            }
            val slope = q.y.subtract(p.y)
                .multiply(q.x.subtract(p.x).mod(P256_P).modInverse(P256_P))
                .mod(P256_P)
            val xr = slope.multiply(slope).subtract(p.x).subtract(q.x).mod(P256_P)
            val yr = slope.multiply(p.x.subtract(xr)).subtract(p.y).mod(P256_P)
            return AffinePoint(xr, yr)
        }
    }
}
