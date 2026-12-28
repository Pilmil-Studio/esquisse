package fr.pilmil.esquisse.provenance

import android.os.Build
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyInfo
import android.security.keystore.KeyProperties
import android.security.keystore.StrongBoxUnavailableException
import java.security.KeyFactory
import java.security.KeyPairGenerator
import java.security.KeyStore
import java.security.MessageDigest
import java.security.PrivateKey
import java.security.PublicKey
import java.security.Signature
import java.security.spec.ECGenParameterSpec
import java.security.spec.X509EncodedKeySpec
import java.time.Instant
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter
import java.util.Base64

/**
 * Signataire ECDSA P-256 (`ES256`) adossé à `AndroidKeyStore` (`StrongBox` -> `TEE` -> `software`).
 * La clé privée ne quitte jamais le magasin sécurisé.
 */
class AndroidKeystoreSigner(
    private val keyAlias: String = DEFAULT_KEY_ALIAS,
) : ProvenanceSigner {

    private val keyStore: KeyStore by lazy {
        KeyStore.getInstance(ANDROID_KEYSTORE).apply { load(null) }
    }

    @Volatile
    private var cachedBacking: ProvenanceKeyBacking? = null

    override val backing: ProvenanceKeyBacking
        get() {
            cachedBacking?.let { return it }
            val resolved = resolveBacking()
            cachedBacking = resolved
            return resolved
        }

    override fun ensurePublicKeySpki(): ByteArray {
        val cert = ensureEntry().certificate
        return cert.publicKey.encoded
    }

    override fun keyFingerprintSha256Hex(): String =
        sha256Hex(ensurePublicKeySpki())

    override fun shortKeyId(): String =
        ShortKeyId.fromFingerprintHex(keyFingerprintSha256Hex()) ?: "ESQ-0000-0000-0000"

    override fun signWithDomain(domainPrefixWithNul: ByteArray, payload: ByteArray): ByteArray {
        val entry = ensureEntry()
        val derSig = Signature.getInstance("SHA256withECDSA").run {
            initSign(entry.privateKey)
            update(domainPrefixWithNul)
            update(payload)
            sign()
        }
        return EcDsaEncoding.derToP1363OrNull(derSig)
            ?: error("Signature DER ECDSA P-256 invalide produite par AndroidKeyStore")
    }

    /**
     * L'attestation matérielle est **désactivée par défaut** (`challenge == null`).
     * Android Keystore ne permettant pas d'attester rétroactivement une clé persistante sans
     * la régénérer, une clé temporaire atteste la présence StrongBox/TEE de l'appareil avec
     * un défi lié à la clé publique et au manifeste (`SHA-256(spki || manifest || nonce)`).
     */
    override fun attestationChainPem(challenge: ByteArray?): List<String> {
        if (challenge == null || challenge.isEmpty()) return emptyList()
        return runCatching {
            val attAlias = "${keyAlias}_att_tmp"
            generateKeyPair(attAlias, preferStrongBox = true, attestationChallenge = challenge)
            val chain = try {
                keyStore.getCertificateChain(attAlias)?.toList().orEmpty()
            } finally {
                runCatching { keyStore.deleteEntry(attAlias) }
            }
            chain.map { cert ->
                val b64 = Base64.getMimeEncoder(64, "\n".toByteArray(Charsets.US_ASCII))
                    .encodeToString(cert.encoded)
                "-----BEGIN CERTIFICATE-----\n$b64\n-----END CERTIFICATE-----"
            }
        }.getOrElse { emptyList() }
    }

    private fun ensureEntry(): KeyStore.PrivateKeyEntry {
        val existing = keyStore.getEntry(keyAlias, null) as? KeyStore.PrivateKeyEntry
        if (existing != null) return existing
        generateKeyPair(keyAlias, preferStrongBox = true, attestationChallenge = null)
        return (keyStore.getEntry(keyAlias, null) as? KeyStore.PrivateKeyEntry)
            ?: error("Impossible de créer la clé d'authenticité dans AndroidKeyStore")
    }

    private fun generateKeyPair(
        alias: String,
        preferStrongBox: Boolean,
        attestationChallenge: ByteArray?,
    ) {
        val kpg = KeyPairGenerator.getInstance(KeyProperties.KEY_ALGORITHM_EC, ANDROID_KEYSTORE)
        fun buildSpec(useStrongBox: Boolean): KeyGenParameterSpec {
            val builder = KeyGenParameterSpec.Builder(alias, KeyProperties.PURPOSE_SIGN)
                .setAlgorithmParameterSpec(ECGenParameterSpec("secp256r1"))
                .setDigests(KeyProperties.DIGEST_SHA256)
            if (attestationChallenge != null && attestationChallenge.isNotEmpty()) {
                builder.setAttestationChallenge(attestationChallenge)
            }
            if (useStrongBox && Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                builder.setIsStrongBoxBacked(true)
            }
            return builder.build()
        }

        if (preferStrongBox) {
            try {
                kpg.initialize(buildSpec(useStrongBox = true))
                kpg.generateKeyPair()
                return
            } catch (_: StrongBoxUnavailableException) {
                // Repli vers TEE / magasin standard documenté honnêtement par resolveBacking().
            } catch (_: Exception) {
                // Certains appareils lèvent ProviderException au lieu de StrongBoxUnavailableException.
            }
        }
        kpg.initialize(buildSpec(useStrongBox = false))
        kpg.generateKeyPair()
    }

    private fun resolveBacking(): ProvenanceKeyBacking {
        return runCatching {
            val entry = ensureEntry()
            val factory = KeyFactory.getInstance(entry.privateKey.algorithm, ANDROID_KEYSTORE)
            val info = factory.getKeySpec(entry.privateKey, KeyInfo::class.java)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                when (info.securityLevel) {
                    KeyProperties.SECURITY_LEVEL_STRONGBOX -> ProvenanceKeyBacking.STRONGBOX
                    KeyProperties.SECURITY_LEVEL_TRUSTED_ENVIRONMENT -> ProvenanceKeyBacking.TEE
                    else -> ProvenanceKeyBacking.SOFTWARE
                }
            } else {
                @Suppress("DEPRECATION")
                if (info.isInsideSecureHardware) ProvenanceKeyBacking.TEE else ProvenanceKeyBacking.SOFTWARE
            }
        }.getOrDefault(ProvenanceKeyBacking.UNKNOWN)
    }

    companion object {
        const val ANDROID_KEYSTORE: String = "AndroidKeyStore"
        const val DEFAULT_KEY_ALIAS: String = "esquisse_provenance_p256_v1"

        fun sha256(data: ByteArray): ByteArray =
            MessageDigest.getInstance("SHA-256").digest(data)

        fun sha256Hex(data: ByteArray): String =
            EcDsaEncoding.hexEncode(sha256(data))

        fun currentUtcIso(): String =
            DateTimeFormatter.ISO_INSTANT.format(Instant.now().atOffset(ZoneOffset.UTC))

        fun verifyEs256(
            spkiBytes: ByteArray,
            sigRaw64: ByteArray,
            domainPrefixWithNul: ByteArray,
            payload: ByteArray,
        ): Boolean {
            if (spkiBytes.isEmpty() || sigRaw64.size != EcDsaEncoding.P256_IEEE_SIG_BYTES) return false
            val derSig = EcDsaEncoding.p1363ToDerOrNull(sigRaw64) ?: return false
            return try {
                val pub: PublicKey = KeyFactory.getInstance("EC")
                    .generatePublic(X509EncodedKeySpec(spkiBytes))
                Signature.getInstance("SHA256withECDSA").run {
                    initVerify(pub)
                    update(domainPrefixWithNul)
                    update(payload)
                    verify(derSig)
                }
            } catch (_: Exception) {
                false
            }
        }

        fun buildKeyCard(
            signer: ProvenanceSigner,
            artistName: String,
            createdUtc: String = currentUtcIso(),
            revoked: Boolean = false,
            revocation: ProvenanceRevocation? = null,
            rotation: ProvenanceRotation? = null,
        ): ProvenanceKeyCard {
            val spki = signer.ensurePublicKeySpki()
            val fp = sha256Hex(spki)
            return ProvenanceKeyCard(
                artistName = artistName.trim(),
                publicKeySpkiB64 = EcDsaEncoding.base64UrlEncode(spki),
                keyFingerprintSha256 = fp,
                shortId = ShortKeyId.fromFingerprintHex(fp) ?: "ESQ-0000-0000-0000",
                keyBacking = signer.backing,
                createdUtc = createdUtc,
                revoked = revoked,
                revocation = revocation,
                rotation = rotation,
            )
        }

        fun buildSignedRevocation(
            signer: ProvenanceSigner,
            reason: String,
            utcIso: String = currentUtcIso(),
        ): ProvenanceRevocation {
            val payloadBytes = "revoke:${signer.keyFingerprintSha256Hex()}:$utcIso:${reason.trim()}"
                .encodeToByteArray()
            val sigRaw = signer.signWithDomain(ProvenanceDomains.KEY_REVOKE, payloadBytes)
            return ProvenanceRevocation(
                payloadUtf8B64 = EcDsaEncoding.base64UrlEncode(payloadBytes),
                sigB64 = EcDsaEncoding.base64UrlEncode(sigRaw),
            )
        }

        fun buildSignedRotation(
            oldSigner: ProvenanceSigner,
            newPublicKeySpki: ByteArray,
            utcIso: String = currentUtcIso(),
        ): ProvenanceRotation {
            val newFp = sha256Hex(newPublicKeySpki)
            val payloadBytes = "rotate:${oldSigner.keyFingerprintSha256Hex()}:$newFp:$utcIso"
                .encodeToByteArray()
            val sigRaw = oldSigner.signWithDomain(ProvenanceDomains.KEY_ROTATE, payloadBytes)
            return ProvenanceRotation(
                newPublicKeySpkiB64 = EcDsaEncoding.base64UrlEncode(newPublicKeySpki),
                payloadUtf8B64 = EcDsaEncoding.base64UrlEncode(payloadBytes),
                sigB64 = EcDsaEncoding.base64UrlEncode(sigRaw),
            )
        }

        fun buildEnvelope(
            signer: ProvenanceSigner,
            manifestBytes: ByteArray,
            attestationChallenge: ByteArray? = null,
            externalTimestamps: List<ProvenanceTimestampEntry> = emptyList(),
        ): ProvenanceEnvelope {
            val spki = signer.ensurePublicKeySpki()
            val fp = sha256Hex(spki)
            val sigRaw = signer.signManifestBytes(manifestBytes)
            val proofDigest = MessageDigest.getInstance("SHA-256").run {
                update(manifestBytes)
                update(sigRaw)
                EcDsaEncoding.hexEncode(digest())
            }
            val boundChallenge = attestationChallenge?.takeIf { it.isNotEmpty() }?.let { nonce ->
                MessageDigest.getInstance("SHA-256").run {
                    update(spki)
                    update(manifestBytes)
                    update(nonce)
                    digest()
                }
            }
            return ProvenanceEnvelope(
                envelopeVersion = 1,
                manifestUtf8B64 = EcDsaEncoding.base64UrlEncode(manifestBytes),
                manifestSha256 = sha256Hex(manifestBytes),
                signature = ProvenanceSignature(
                    alg = "ES256",
                    sigB64 = EcDsaEncoding.base64UrlEncode(sigRaw),
                    publicKeySpkiB64 = EcDsaEncoding.base64UrlEncode(spki),
                    keyFingerprintSha256 = fp,
                    keyBacking = signer.backing,
                    attestationChainPem = signer.attestationChainPem(boundChallenge),
                ),
                proofDigestSha256 = proofDigest,
                externalTimestamps = externalTimestamps,
            )
        }
    }
}

/**
 * Signataire logiciel P-256 en mémoire pour les tests JVM et la parité croisée (jamais utilisé
 * pour les clés de production sur appareil matériel).
 */
class SoftwareEcdsaP256Signer(
    private val privateKey: PrivateKey,
    private val publicKey: PublicKey,
) : ProvenanceSigner {
    override val backing: ProvenanceKeyBacking = ProvenanceKeyBacking.SOFTWARE

    override fun ensurePublicKeySpki(): ByteArray = publicKey.encoded

    override fun keyFingerprintSha256Hex(): String =
        AndroidKeystoreSigner.sha256Hex(ensurePublicKeySpki())

    override fun shortKeyId(): String =
        ShortKeyId.fromFingerprintHex(keyFingerprintSha256Hex()) ?: "ESQ-0000-0000-0000"

    override fun signWithDomain(domainPrefixWithNul: ByteArray, payload: ByteArray): ByteArray {
        val der = Signature.getInstance("SHA256withECDSA").run {
            initSign(privateKey)
            update(domainPrefixWithNul)
            update(payload)
            sign()
        }
        return EcDsaEncoding.derToP1363OrNull(der)
            ?: error("Conversion DER -> P1363 impossible")
    }

    companion object {
        fun generate(): SoftwareEcdsaP256Signer {
            val kp = KeyPairGenerator.getInstance("EC").run {
                initialize(ECGenParameterSpec("secp256r1"))
                generateKeyPair()
            }
            return SoftwareEcdsaP256Signer(kp.private, kp.public)
        }
    }
}
