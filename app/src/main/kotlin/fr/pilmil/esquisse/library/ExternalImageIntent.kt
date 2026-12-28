package fr.pilmil.esquisse.library

import android.content.Intent
import android.net.Uri
import androidx.core.content.IntentCompat

/** Extrait l'URI d'une image reçue depuis une autre application (ACTION_VIEW / ACTION_SEND). */
object ExternalImageIntent {
    fun extractImageUri(intent: Intent?): Uri? {
        if (intent == null) return null
        return when (intent.action) {
            Intent.ACTION_VIEW -> if (isImageMimeOrNull(intent.type)) intent.data else null
            Intent.ACTION_SEND -> if (isImageMimeOrNull(intent.type)) {
                IntentCompat.getParcelableExtra(intent, Intent.EXTRA_STREAM, Uri::class.java)
            } else {
                null
            }
            else -> null
        }
    }

    internal fun selectImageUriString(
        action: String?,
        mimeType: String?,
        dataUri: String?,
        streamUri: String?,
    ): String? {
        if (!isImageMimeOrNull(mimeType)) return null
        return when (action) {
            Intent.ACTION_VIEW -> dataUri
            Intent.ACTION_SEND -> streamUri
            else -> null
        }
    }

    private fun isImageMimeOrNull(mimeType: String?): Boolean =
        mimeType == null || mimeType.startsWith("image/")
}
