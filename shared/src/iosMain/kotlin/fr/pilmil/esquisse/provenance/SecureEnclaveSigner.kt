@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class)

package fr.pilmil.esquisse.provenance

import kotlinx.cinterop.addressOf
import kotlinx.cinterop.alloc
import kotlinx.cinterop.get
import kotlinx.cinterop.memScoped
import kotlinx.cinterop.ptr
import kotlinx.cinterop.reinterpret
import kotlinx.cinterop.usePinned
import kotlinx.cinterop.value
import platform.CoreFoundation.CFDataCreate
import platform.CoreFoundation.CFDataGetBytePtr
import platform.CoreFoundation.CFDataGetLength
import platform.CoreFoundation.CFDictionaryAddValue
import platform.CoreFoundation.CFDictionaryCreateMutable
import platform.CoreFoundation.CFErrorRefVar
import platform.CoreFoundation.CFNumberCreate
import platform.CoreFoundation.CFRelease
import platform.CoreFoundation.CFTypeRefVar
import platform.CoreFoundation.kCFAllocatorDefault
import platform.CoreFoundation.kCFBooleanTrue
import platform.CoreFoundation.kCFNumberIntType
import platform.CoreFoundation.kCFTypeDictionaryKeyCallBacks
import platform.CoreFoundation.kCFTypeDictionaryValueCallBacks
import platform.Foundation.CFBridgingRetain
import platform.Foundation.NSData
import platform.Foundation.dataWithBytes
import platform.Security.SecAccessControlCreateWithFlags
import platform.Security.SecItemCopyMatching
import platform.Security.SecKeyCopyExternalRepresentation
import platform.Security.SecKeyCopyPublicKey
import platform.Security.SecKeyCreateRandomKey
import platform.Security.SecKeyCreateSignature
import platform.Security.SecKeyRef
import platform.Security.errSecSuccess
import platform.Security.kSecAccessControlPrivateKeyUsage
import platform.Security.kSecAttrAccessibleWhenUnlockedThisDeviceOnly
import platform.Security.kSecAttrApplicationTag
import platform.Security.kSecAttrIsPermanent
import platform.Security.kSecAttrKeyClass
import platform.Security.kSecAttrKeyClassPrivate
import platform.Security.kSecAttrKeySizeInBits
import platform.Security.kSecAttrKeyType
import platform.Security.kSecAttrKeyTypeECSECPrimeRandom
import platform.Security.kSecAttrTokenID
import platform.Security.kSecAttrTokenIDSecureEnclave
import platform.Security.kSecClass
import platform.Security.kSecClassKey
import platform.Security.kSecKeyAlgorithmECDSASignatureMessageX962SHA256
import platform.Security.kSecPrivateKeyAttrs
import platform.Security.kSecReturnRef
import platform.darwin.mach_continuous_time
import platform.darwin.mach_timebase_info
import platform.darwin.mach_timebase_info_data_t

/** Horloge monotone iOS basée sur `mach_continuous_time()`. */
object IosMonotonicClock {
    fun nowMillis(): Long = memScoped {
        val info = alloc<mach_timebase_info_data_t>()
        mach_timebase_info(info.ptr)
        val ticks = mach_continuous_time()
        val denom = info.denom.toULong()
        if (denom == 0uL) return@memScoped 0L
        val nanos = (ticks / denom) * info.numer.toULong()
        (nanos / 1_000_000uL).toLong()
    }
}

/** Résultat d'une signature ECDSA P-256 côté iOS (IEEE P1363 64 octets). */
data class IosSignatureResult(
    val signatureP1363: ByteArray,
    val publicKeySpkiDer: ByteArray,
    val backing: ProvenanceKeyBacking,
)

/**
 * Sceau d'appareil P-256 sur iOS / iPadOS : tente d'abord Secure Enclave
 * (`kSecAttrTokenIDSecureEnclave`), puis se replie sur une clé EC P-256 Keychain
 * logicielle (notamment sur simulateur iPad sans Secure Enclave).
 */
class SecureEnclaveSigner(
    private val keyTag: String = DEFAULT_KEY_TAG,
) {
    private var cachedBacking: ProvenanceKeyBacking = ProvenanceKeyBacking.SOFTWARE

    fun getOrCreateKey(): SecKeyRef? {
        findExistingKey(onlySecureEnclave = true)?.let {
            cachedBacking = ProvenanceKeyBacking.SECURE_ENCLAVE
            return it
        }
        findExistingKey(onlySecureEnclave = false)?.let {
            cachedBacking = ProvenanceKeyBacking.SOFTWARE
            return it
        }
        createKey(useSecureEnclave = true)?.let {
            cachedBacking = ProvenanceKeyBacking.SECURE_ENCLAVE
            return it
        }
        createKey(useSecureEnclave = false)?.let {
            cachedBacking = ProvenanceKeyBacking.SOFTWARE
            return it
        }
        return null
    }

    fun exportPublicKeySpkiDer(): ByteArray? {
        val priv = getOrCreateKey() ?: return null
        return try {
            val pub = SecKeyCopyPublicKey(priv) ?: return null
            try {
                val rawRef = SecKeyCopyExternalRepresentation(pub, null) ?: return null
                try {
                    val len = CFDataGetLength(rawRef).toInt()
                    val ptr = CFDataGetBytePtr(rawRef) ?: return null
                    // Point X9.63 non compressé attendu : 0x04 || X(32) || Y(32) = 65 octets.
                    if (len != 65 || ptr[0].toInt() != 0x04) return null
                    val spki = ByteArray(P256_SPKI_PREFIX.size + len)
                    P256_SPKI_PREFIX.copyInto(spki, 0)
                    for (i in 0 until len) {
                        spki[P256_SPKI_PREFIX.size + i] = ptr[i].toByte()
                    }
                    spki
                } finally {
                    CFRelease(rawRef)
                }
            } finally {
                CFRelease(pub)
            }
        } finally {
            CFRelease(priv)
        }
    }

    fun signManifest(manifestUtf8: ByteArray): IosSignatureResult? {
        val priv = getOrCreateKey() ?: return null
        return try {
            val spki = exportPublicKeySpkiDer() ?: return null
            val message = ByteArray(ProvenanceDomains.SIGNATURE.size + manifestUtf8.size)
            ProvenanceDomains.SIGNATURE.copyInto(message, 0)
            manifestUtf8.copyInto(message, ProvenanceDomains.SIGNATURE.size)
            val der = signRaw(priv, message) ?: return null
            val p1363 = EcDsaEncoding.derToP1363OrNull(der) ?: return null
            IosSignatureResult(
                signatureP1363 = p1363,
                publicKeySpkiDer = spki,
                backing = cachedBacking,
            )
        } finally {
            CFRelease(priv)
        }
    }

    private fun signRaw(priv: SecKeyRef, message: ByteArray): ByteArray? = memScoped {
        val dataRef = message.usePinned { pin ->
            CFDataCreate(kCFAllocatorDefault, pin.addressOf(0).reinterpret(), message.size.toLong())
        } ?: return@memScoped null
        try {
            val errVar = alloc<CFErrorRefVar>()
            val sigRef = SecKeyCreateSignature(
                priv,
                kSecKeyAlgorithmECDSASignatureMessageX962SHA256,
                dataRef,
                errVar.ptr,
            ) ?: return@memScoped null
            try {
                val len = CFDataGetLength(sigRef).toInt()
                val ptr = CFDataGetBytePtr(sigRef) ?: return@memScoped null
                ByteArray(len) { ptr[it].toByte() }
            } finally {
                CFRelease(sigRef)
            }
        } finally {
            CFRelease(dataRef)
        }
    }

    private fun findExistingKey(onlySecureEnclave: Boolean): SecKeyRef? = memScoped {
        val query = CFDictionaryCreateMutable(
            kCFAllocatorDefault,
            6,
            kCFTypeDictionaryKeyCallBacks.ptr,
            kCFTypeDictionaryValueCallBacks.ptr,
        ) ?: return@memScoped null
        val tagData = tagAsNsData()
        val tagRef = CFBridgingRetain(tagData)
        try {
            CFDictionaryAddValue(query, kSecClass, kSecClassKey)
            CFDictionaryAddValue(query, kSecAttrApplicationTag, tagRef)
            CFDictionaryAddValue(query, kSecAttrKeyType, kSecAttrKeyTypeECSECPrimeRandom)
            CFDictionaryAddValue(query, kSecAttrKeyClass, kSecAttrKeyClassPrivate)
            if (onlySecureEnclave) {
                CFDictionaryAddValue(query, kSecAttrTokenID, kSecAttrTokenIDSecureEnclave)
            }
            CFDictionaryAddValue(query, kSecReturnRef, kCFBooleanTrueRef())
            val out = alloc<CFTypeRefVar>()
            val status = SecItemCopyMatching(query, out.ptr)
            if (status == errSecSuccess && out.value != null) {
                @Suppress("UNCHECKED_CAST")
                out.value as SecKeyRef
            } else {
                null
            }
        } finally {
            if (tagRef != null) CFRelease(tagRef)
            CFRelease(query)
        }
    }

    private fun createKey(useSecureEnclave: Boolean): SecKeyRef? = memScoped {
        val attrs = CFDictionaryCreateMutable(
            kCFAllocatorDefault,
            5,
            kCFTypeDictionaryKeyCallBacks.ptr,
            kCFTypeDictionaryValueCallBacks.ptr,
        ) ?: return@memScoped null
        val privAttrs = CFDictionaryCreateMutable(
            kCFAllocatorDefault,
            3,
            kCFTypeDictionaryKeyCallBacks.ptr,
            kCFTypeDictionaryValueCallBacks.ptr,
        ) ?: run {
            CFRelease(attrs)
            return@memScoped null
        }
        val keySizeVar = alloc<kotlinx.cinterop.IntVar>()
        keySizeVar.value = 256
        val keySizeNum = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, keySizeVar.ptr)
        val tagRef = CFBridgingRetain(tagAsNsData())
        val accessControl = if (useSecureEnclave) {
            SecAccessControlCreateWithFlags(
                kCFAllocatorDefault,
                kSecAttrAccessibleWhenUnlockedThisDeviceOnly,
                kSecAccessControlPrivateKeyUsage,
                null,
            )
        } else {
            null
        }
        try {
            CFDictionaryAddValue(privAttrs, kSecAttrIsPermanent, kCFBooleanTrueRef())
            CFDictionaryAddValue(privAttrs, kSecAttrApplicationTag, tagRef)
            if (accessControl != null) {
                CFDictionaryAddValue(privAttrs, platform.Security.kSecAttrAccessControl, accessControl)
            }
            CFDictionaryAddValue(attrs, kSecAttrKeyType, kSecAttrKeyTypeECSECPrimeRandom)
            CFDictionaryAddValue(attrs, kSecAttrKeySizeInBits, keySizeNum)
            if (useSecureEnclave) {
                CFDictionaryAddValue(attrs, kSecAttrTokenID, kSecAttrTokenIDSecureEnclave)
            }
            CFDictionaryAddValue(attrs, kSecPrivateKeyAttrs, privAttrs)
            val errVar = alloc<CFErrorRefVar>()
            SecKeyCreateRandomKey(attrs, errVar.ptr)
        } finally {
            if (accessControl != null) CFRelease(accessControl)
            if (tagRef != null) CFRelease(tagRef)
            if (keySizeNum != null) CFRelease(keySizeNum)
            CFRelease(privAttrs)
            CFRelease(attrs)
        }
    }

    private fun tagAsNsData(): NSData {
        val bytes = keyTag.encodeToByteArray()
        return bytes.usePinned { pin ->
            NSData.dataWithBytes(pin.addressOf(0), bytes.size.toULong())
        }
    }

    private fun kCFBooleanTrueRef() = kCFBooleanTrue

    companion object {
        const val DEFAULT_KEY_TAG = "fr.pilmil.esquisse.provenance.p256.v1"

        // En-tête ASN.1 DER fixe pour SubjectPublicKeyInfo EC P-256 (prime256v1, 26 octets).
        private val P256_SPKI_PREFIX = byteArrayOf(
            0x30, 0x59,
            0x30, 0x13,
            0x06, 0x07, 0x2a, 0x86.toByte(), 0x48, 0xce.toByte(), 0x3d, 0x02, 0x01,
            0x06, 0x08, 0x2a, 0x86.toByte(), 0x48, 0xce.toByte(), 0x3d, 0x03, 0x01, 0x07,
            0x03, 0x42, 0x00,
        )
    }
}
