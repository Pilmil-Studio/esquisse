package fr.pilmil.esquisse.ui

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.prefs.AbrBrushImporter
import fr.pilmil.esquisse.prefs.BrushTipImporter
import fr.pilmil.esquisse.prefs.BrushTipStore
import fr.pilmil.esquisse.prefs.CustomBrush
import fr.pilmil.esquisse.prefs.CustomBrushStore

/** Fichier de brosse choisi : [bytes] vaut null s'il est illisible ou trop lourd. */
internal class BrushFile(val name: String, val bytes: ByteArray?)

/**
 * Bilan d'un import en lot.
 *
 * @property rejected noms des fichiers dont rien n'a pu être lu.
 * @property libraryFull des brosses lisibles n'ont pas trouvé de place.
 */
internal data class BrushBatchResult(
    val added: List<CustomBrush>,
    val brushes: List<CustomBrush>,
    val rejected: List<String>,
    val libraryFull: Boolean,
)

/** Import de plusieurs fichiers `.esqbrush`, `.abr`, `.gbr` ou image ; un fichier en défaut n'arrête pas les autres. */
internal object BrushBatchImport {
    fun run(files: Sequence<BrushFile>, tips: BrushTipStore, store: CustomBrushStore): BrushBatchResult {
        val added = ArrayList<CustomBrush>()
        val rejected = ArrayList<String>()
        var full = false
        files.forEach { file ->
            val bytes = file.bytes
            when {
                bytes == null -> rejected += file.name
                AbrBrushImporter.looksLikeAbr(bytes) -> {
                    val pack = AbrBrushImporter.importIntoLibrary(bytes, file.name.substringBeforeLast('.'), tips, store)
                    added += pack.added
                    full = full || pack.libraryFull
                    if (pack.source.tips.isEmpty() || pack.saveFailed) rejected += file.name
                }
                store.loadAll().size >= CustomBrushStore.MAX_CUSTOM_BRUSHES -> full = true
                else -> {
                    val brush = decode(bytes, file.name, tips)
                    if (brush != null && store.addOrUpdate(brush) != null) {
                        added += brush
                    } else {
                        brush?.adjustment?.dynamics?.bitmapTipId?.takeIf { it >= 0 }?.let(tips::delete)
                        rejected += file.name
                    }
                }
            }
        }
        return BrushBatchResult(added, store.loadAll(), rejected, full)
    }

    private fun decode(bytes: ByteArray, name: String, tips: BrushTipStore): CustomBrush? =
        if (bytes.firstOrNull { !it.toInt().toChar().isWhitespace() } == '{'.code.toByte()) {
            CustomBrushStore.decodeEsqBrush(bytes.toString(Charsets.UTF_8))
        } else {
            BrushTipImporter.importFromBytes(bytes, name, tips)
        }

    /** Lit chaque fichier au moment de l'importer : un seul est en mémoire à la fois. */
    fun read(context: Context, uris: List<Uri>): Sequence<BrushFile> = uris.asSequence().map { uri ->
        val resolver = context.contentResolver
        val name = runCatching {
            resolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)
                ?.use { if (it.moveToFirst()) it.getString(0) else null }
        }.getOrNull() ?: uri.lastPathSegment?.substringAfterLast('/').orEmpty()
        val bytes = runCatching { resolver.openInputStream(uri)?.use(AbrBrushImporter::readBounded) }.getOrNull()
        BrushFile(name, bytes)
    }

    /** Phrases du bilan, dans l'ordre : ce qui est entré, ce qui manque de place, ce qui n'a pas pu être lu. */
    fun message(context: Context, result: BrushBatchResult): String {
        val res = context.resources
        return buildList {
            if (result.added.isNotEmpty()) {
                add(res.getQuantityString(R.plurals.brush_import_added, result.added.size, result.added.size))
            }
            if (result.libraryFull) add(context.getString(R.string.brush_import_full, CustomBrushStore.MAX_CUSTOM_BRUSHES))
            if (result.rejected.isNotEmpty()) {
                add(
                    res.getQuantityString(
                        R.plurals.brush_import_rejected,
                        result.rejected.size,
                        result.rejected.size,
                        result.rejected.take(MAX_NAMES).joinToString(", "),
                    ),
                )
            }
        }.joinToString(" ").ifEmpty { context.getString(R.string.brush_import_invalid) }
    }

    private const val MAX_NAMES = 2
}
