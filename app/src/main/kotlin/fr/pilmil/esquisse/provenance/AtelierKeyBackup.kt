package fr.pilmil.esquisse.provenance

import fr.pilmil.core.platform.backup.AndroidBackupVault
import fr.pilmil.core.platform.backup.BackupVault
import fr.pilmil.core.platform.backup.CorruptedBackupException
import fr.pilmil.esquisse.library.SimpleJson
import java.util.Base64

data class RestoredAtelierKeyBackup(
    val entropy16: ByteArray,
    val artistName: String,
    val wordlistLang: Bip39Language,
    val createdUtc: String,
) {
    override fun equals(other: Any?): Boolean =
        this === other || (other is RestoredAtelierKeyBackup &&
            entropy16.contentEquals(other.entropy16) &&
            artistName == other.artistName &&
            wordlistLang == other.wordlistLang &&
            createdUtc == other.createdUtc)

    override fun hashCode(): Int {
        var result = entropy16.contentHashCode()
        result = 31 * result + artistName.hashCode()
        result = 31 * result + wordlistLang.hashCode()
        result = 31 * result + createdUtc.hashCode()
        return result
    }
}

/**
 * Sauvegarde et restauration chiffrées de la Clé d'atelier via [BackupVault] (`.pilmil` v1,
 * compatible binaire Android `AndroidBackupVault` <-> iOS `IosBackupVault`).
 */
class AtelierKeyBackup(
    private val vault: BackupVault = AndroidBackupVault(),
    private val clockUtc: () -> String = { AndroidKeystoreSigner.currentUtcIso() },
) {
    /**
     * Chiffre [entropy16] (16 octets) et ses métadonnées dans un conteneur `.pilmil`.
     * Efface systématiquement [passphrase] et [entropy16] dans `finally`.
     */
    fun exportEncryptedBackup(
        entropy16: ByteArray,
        artistName: String,
        wordlistLang: Bip39Language,
        passphrase: CharArray,
        createdUtc: String = clockUtc(),
    ): ByteArray {
        try {
            require(entropy16.size == Bip39Mnemonic.ENTROPY_BYTES_12) {
                "Entropie 128 bits (16 octets) attendue"
            }
            require(passphrase.size >= MIN_PASSPHRASE_LENGTH) {
                "La phrase secrète doit contenir au moins $MIN_PASSPHRASE_LENGTH caractères"
            }
            val payload = SimpleJson.formatCompactObject(
                linkedMapOf(
                    "format" to FORMAT_ID,
                    "version" to FORMAT_VERSION,
                    "entropy_b64" to EcDsaEncoding.base64UrlEncode(entropy16),
                    "artist_name" to artistName.trim(),
                    "wordlist_lang" to wordlistLang.code,
                    "created_utc" to createdUtc,
                ),
            )
            return vault.encrypt(payload, passphrase)
        } finally {
            clearSecrets(passphrase, entropy16)
        }
    }

    /**
     * Déchiffre un conteneur `.pilmil` et restitue `entropy16`, `artistName`, `wordlistLang` et `createdUtc`.
     * Efface systématiquement [passphrase] dans `finally`.
     */
    fun restoreEncryptedBackup(
        container: ByteArray,
        passphrase: CharArray,
    ): RestoredAtelierKeyBackup {
        try {
            require(passphrase.size >= MIN_PASSPHRASE_LENGTH) {
                "La phrase secrète doit contenir au moins $MIN_PASSPHRASE_LENGTH caractères"
            }
            val payloadJson = vault.decrypt(container, passphrase)
            val root = SimpleJson.parseObjectOrNull(payloadJson)
                ?: throw CorruptedBackupException("Charge utile JSON invalide")
            val format = root["format"] as? String
            val version = (root["version"] as? Number)?.toInt()
            if (format != FORMAT_ID || version != FORMAT_VERSION) {
                throw CorruptedBackupException("Format ou version de sauvegarde de clé non supporté")
            }
            val entropyB64 = root["entropy_b64"] as? String
                ?: throw CorruptedBackupException("Entropie absente de la sauvegarde")
            val entropy = decodeBase64Flexible(entropyB64)
                ?: throw CorruptedBackupException("Encodage d'entropie invalide")
            if (entropy.size != Bip39Mnemonic.ENTROPY_BYTES_12) {
                entropy.fill(0)
                throw CorruptedBackupException("Taille d'entropie invalide (${entropy.size} octets)")
            }
            val langCode = root["wordlist_lang"] as? String
            val lang = Bip39Language.entries.firstOrNull { it.code == langCode } ?: Bip39Language.EN
            val artistName = (root["artist_name"] as? String)?.trim().orEmpty()
            val createdUtc = (root["created_utc"] as? String).orEmpty()
            return RestoredAtelierKeyBackup(
                entropy16 = entropy,
                artistName = artistName,
                wordlistLang = lang,
                createdUtc = createdUtc,
            )
        } finally {
            clearSecrets(passphrase, null)
        }
    }

    private fun clearSecrets(passphrase: CharArray, entropy: ByteArray?) {
        passphrase.fill('\u0000')
        entropy?.fill(0)
    }

    private fun decodeBase64Flexible(raw: String): ByteArray? {
        EcDsaEncoding.base64UrlDecodeOrNull(raw)?.let { return it }
        return runCatching { Base64.getDecoder().decode(raw) }.getOrNull()
    }

    companion object {
        const val FORMAT_ID = "esquisse-atelier-key-backup"
        const val FORMAT_VERSION = 1
        const val MIN_PASSPHRASE_LENGTH = 8
    }
}
