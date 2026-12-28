package fr.pilmil.esquisse.export

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import fr.pilmil.esquisse.atelier.WorkspaceMode
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.GridType
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.PaperTint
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
        val decoded = decodeBounded(context, uri, memoryBudget.canvasWidth.coerceAtLeast(memoryBudget.canvasHeight))
            ?: return null
        return try {
            val existing = repository.listCarnets()
            val carnet = existing.firstOrNull { it.meta.id == preferredCarnetId }
                ?: existing.firstOrNull()
                ?: repository.createCarnet(defaultCarnetTitle)
            val sheet = repository.createFeuillet(
                carnetId = carnet.meta.id,
                title = importTitle,
                paperColorArgb = PaperTint.DEFAULT.argb,
                gridType = GridType.NONE,
                widthPx = decoded.width,
                heightPx = decoded.height,
            ) ?: return null

            val writer = HeadlessPageWriter(memoryBudget.totalCeilingBytes)
            try {
                writer.write(
                    sheet.dir,
                    decoded,
                    PdfPagePlan(
                        canvasWidth = decoded.width,
                        canvasHeight = decoded.height,
                        contentLeft = 0,
                        contentTop = 0,
                        contentWidth = decoded.width,
                        contentHeight = decoded.height,
                    ),
                )
            } finally {
                writer.close()
            }
            repository.saveFeuilletWorkspaceMode(sheet.dir, WorkspaceMode.ATELIER)
            repository.findFeuillet(sheet.carnetId, sheet.meta.id) ?: sheet
        } finally {
            decoded.recycle()
        }
    }

    private fun decodeBounded(context: Context, uri: Uri, maxSidePx: Int): Bitmap? {
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        context.contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, bounds) }
        if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return null
        val limit = maxSidePx.coerceAtLeast(512)
        var sample = 1
        while (max(bounds.outWidth, bounds.outHeight) / sample > limit) sample *= 2
        val opts = BitmapFactory.Options().apply {
            inSampleSize = sample
            inPreferredConfig = Bitmap.Config.ARGB_8888
            inPremultiplied = false
        }
        return context.contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, opts) }
    }
}
