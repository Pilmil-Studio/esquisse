package fr.pilmil.esquisse.export

import android.content.ContentValues
import android.content.Context
import android.os.Environment
import android.provider.MediaStore
import java.io.File
import java.io.IOException
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/** Enregistre un export du cache dans la médiathèque (Movies/Esquisse ou Pictures/Esquisse), sans permission sur API 29+. */
object MediaStoreSaver {
    const val FOLDER = "Esquisse"

    /** Titre réduit aux lettres (accents compris), chiffres, `_` et `-`, 40 caractères au plus ; vide si rien d'exploitable. */
    fun sanitizeTitle(title: String): String =
        title.trim().replace(Regex("[^\\p{L}\\p{N}_-]"), "_").replace(Regex("_{2,}"), "_").trim('_').take(40)

    /** `Esquisse_<titre>_<yyyyMMdd-HHmm>.<ext>` (le titre est omis s'il est vide). */
    fun displayName(title: String, ext: String, now: Date = Date()): String {
        val stamp = SimpleDateFormat("yyyyMMdd-HHmm", Locale.ROOT).format(now)
        val t = sanitizeTitle(title)
        return if (t.isEmpty()) "Esquisse_$stamp.$ext" else "Esquisse_${t}_$stamp.$ext"
    }

    /** Copie [src] en flux dans MediaStore ; à appeler hors du thread principal. Lève [IOException] en cas d'échec. */
    fun save(context: Context, src: File, mime: String, displayName: String) {
        val video = mime.startsWith("video/")
        val collection = if (video) MediaStore.Video.Media.EXTERNAL_CONTENT_URI else MediaStore.Images.Media.EXTERNAL_CONTENT_URI
        val root = if (video) Environment.DIRECTORY_MOVIES else Environment.DIRECTORY_PICTURES
        val resolver = context.contentResolver
        val values = ContentValues().apply {
            put(MediaStore.MediaColumns.DISPLAY_NAME, displayName)
            put(MediaStore.MediaColumns.MIME_TYPE, mime)
            put(MediaStore.MediaColumns.RELATIVE_PATH, "$root/$FOLDER")
            put(MediaStore.MediaColumns.IS_PENDING, 1)
        }
        val uri = resolver.insert(collection, values) ?: throw IOException("Insertion MediaStore impossible")
        try {
            val out = resolver.openOutputStream(uri) ?: throw IOException("Flux de sortie indisponible")
            out.use { o -> src.inputStream().use { it.copyTo(o) } }
            val done = ContentValues().apply { put(MediaStore.MediaColumns.IS_PENDING, 0) }
            resolver.update(uri, done, null, null)
        } catch (t: Throwable) {
            resolver.delete(uri, null, null)
            throw t
        }
    }
}
