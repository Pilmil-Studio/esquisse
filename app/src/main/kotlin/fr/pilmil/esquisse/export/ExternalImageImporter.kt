package fr.pilmil.esquisse.export

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Matrix
import android.media.ExifInterface
import android.net.Uri
import fr.pilmil.esquisse.atelier.WorkspaceMode
import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.LibraryRepository
import kotlin.math.max

/**
 * Importe une image externe (ACTION_VIEW / ACTION_SEND) dans un nouveau feuillet
 * en réutilisant [HeadlessPageWriter], sans aucune requête réseau.
 */
object ExternalImageImporter {
    fun importIntoNewFeuillet(
        context: Context,
        repository: LibraryRepository,
        memoryBudget: MemoryBudgetResult,
        uri: Uri,
        defaultCarnetTitle: String,
        importTitle: String,
        preferredCarnetId: String = "",
    ): FeuilletEntry? {
        val decoded = decode(context, uri, max(memoryBudget.canvasWidth, memoryBudget.canvasHeight)) ?: return null
        try {
            val plan = planFor(decoded.width, decoded.height, memoryBudget)
            val existing = repository.listCarnets()
            val carnet = existing.firstOrNull { it.meta.id == preferredCarnetId }
                ?: existing.firstOrNull()
                ?: repository.createCarnet(defaultCarnetTitle)
            // Brouillon masqué : un échec ne laisse pas de feuillet vide dans la galerie.
            val draft = repository.prepareImportedPage(carnet.meta.id, importTitle, plan.canvasWidth, plan.canvasHeight)
                ?: return null
            var sheet: FeuilletEntry? = null
            try {
                HeadlessPageWriter(layerName = importTitle).use { it.write(draft.dir, decoded, plan) }
                sheet = repository.publishImportedPage(draft)
            } finally {
                if (sheet == null) repository.discardImportedPage(draft)
            }
            if (sheet == null) return null
            repository.saveFeuilletWorkspaceMode(sheet.dir, WorkspaceMode.ATELIER)
            return repository.findFeuillet(sheet.carnetId, sheet.meta.id) ?: sheet
        } finally {
            decoded.recycle()
        }
    }

    /**
     * Toile que l'écran de dessin rouvrira telle quelle : une taille que `clampDimensionsToBudget` changerait donnerait
     * un document écrit dans d'autres dimensions que la toile. Le moteur ajuste l'image à la toile.
     */
    internal fun planFor(imageWidth: Int, imageHeight: Int, budget: MemoryBudgetResult): PdfPagePlan {
        val (width, height) = MemoryBudget.clampDimensionsToBudget(imageWidth, imageHeight, budget)
        return PdfPagePlan(
            canvasWidth = width,
            canvasHeight = height,
            contentLeft = 0,
            contentTop = 0,
            contentWidth = width,
            contentHeight = height,
        )
    }

    /** Plus grande puissance de deux qui garde le grand côté au moins égal à [targetSidePx]. */
    internal fun sampleSizeFor(width: Int, height: Int, targetSidePx: Int): Int {
        var sample = 1
        while (max(width, height) / (sample * 2) >= targetSidePx.coerceAtLeast(1)) sample *= 2
        return sample
    }

    private fun decode(context: Context, uri: Uri, targetSidePx: Int): Bitmap? {
        val resolver = context.contentResolver
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        resolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, bounds) }
        if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return null
        val options = BitmapFactory.Options().apply {
            inSampleSize = sampleSizeFor(bounds.outWidth, bounds.outHeight, targetSidePx)
            inPreferredConfig = Bitmap.Config.ARGB_8888
            inPremultiplied = false
        }
        val bitmap = resolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, options) } ?: return null
        // Un bitmap transparent non prémultiplié ne se redessine pas ; les photos orientées par EXIF sont opaques.
        if (bitmap.hasAlpha()) return bitmap
        val orientation = runCatching {
            resolver.openInputStream(uri)?.use {
                ExifInterface(it).getAttributeInt(ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL)
            }
        }.getOrNull()
        val matrix = orientationMatrix(orientation) ?: return bitmap
        return Bitmap.createBitmap(bitmap, 0, 0, bitmap.width, bitmap.height, matrix, true).also { bitmap.recycle() }
    }

    private fun orientationMatrix(orientation: Int?): Matrix? {
        val (degrees, mirrored) = when (orientation) {
            ExifInterface.ORIENTATION_FLIP_HORIZONTAL -> 0f to true
            ExifInterface.ORIENTATION_ROTATE_180 -> 180f to false
            ExifInterface.ORIENTATION_FLIP_VERTICAL -> 180f to true
            ExifInterface.ORIENTATION_TRANSPOSE -> 90f to true
            ExifInterface.ORIENTATION_ROTATE_90 -> 90f to false
            ExifInterface.ORIENTATION_TRANSVERSE -> 270f to true
            ExifInterface.ORIENTATION_ROTATE_270 -> 270f to false
            else -> return null
        }
        return Matrix().apply {
            postRotate(degrees)
            if (mirrored) postScale(-1f, 1f)
        }
    }
}
