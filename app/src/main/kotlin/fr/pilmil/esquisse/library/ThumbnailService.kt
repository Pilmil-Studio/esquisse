package fr.pilmil.esquisse.library

import android.graphics.Bitmap
import android.util.Log
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.EsquisseFiles
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.ByteBuffer

/**
 * Service de gestion et de génération des vignettes (thumbnails) de feuillets.
 *
 * Responsabilités :
 * - Détection des vignettes manquantes ou invalides.
 * - Résolution du chemin du fichier de vignette (`thumb.png`).
 * - Rendu hors-écran (headless) via le moteur C++ [EsquisseEngine.renderThumbnail]
 *   sur un fil d'arrière-plan, un feuillet à la fois pour respecter le budget mémoire.
 * - Écriture atomique (fichier temporaire puis renommage).
 */
object ThumbnailService {

    const val THUMB_MAX_SIDE = 512
    const val HEADLESS_BUDGET = 24L * 1024L * 1024L

    private val mutex = Mutex()

    /**
     * Résout l'emplacement standard du fichier de vignette pour un dossier de feuillet donné.
     */
    fun thumbnailFileFor(feuilletDir: File): File =
        File(feuilletDir, LibraryRepository.THUMB_FILE)

    /**
     * Détermine si une vignette est manquante ou invalide (inexistante, dossier ou vide).
     */
    fun isThumbnailMissing(file: File?): Boolean =
        file == null || !file.isFile || file.length() <= 0L

    /**
     * Détermine si un [FeuilletEntry] manque de vignette valide.
     */
    fun isThumbnailMissing(feuillet: FeuilletEntry): Boolean =
        isThumbnailMissing(feuillet.thumbFile)

    /**
     * Filtre une liste de feuillets pour ne retenir que ceux sans vignette valide.
     */
    fun findFeuilletsMissingThumbnails(feuillets: List<FeuilletEntry>): List<FeuilletEntry> =
        feuillets.filter { isThumbnailMissing(it) }

    /**
     * Compresse un [Bitmap] en PNG et l'écrit de manière atomique dans [targetFile].
     */
    fun saveThumbnailBitmap(targetFile: File, bitmap: Bitmap): Boolean {
        return try {
            val out = ByteArrayOutputStream()
            val ok = bitmap.compress(Bitmap.CompressFormat.PNG, 95, out)
            if (!ok) return false
            LibraryRepository.atomicWriteBytes(targetFile, out.toByteArray())
            true
        } catch (t: Throwable) {
            Log.w("ThumbnailService", "Erreur écriture vignette dans $targetFile", t)
            false
        }
    }

    /**
     * Génère la vignette d'un feuillet via le moteur C++ en mode sans écran (headless).
     * Exécute un seul feuillet à la fois (protégé par un [Mutex]) pour respecter le budget mémoire (appareil 2 Go).
     * Écriture atomique en PNG ≤ 512 px.
     *
     * @return true si la vignette a été générée et écrite avec succès.
     */
    suspend fun generateThumbnailHeadless(
        feuillet: FeuilletEntry,
        maxSide: Int = THUMB_MAX_SIDE,
        budgetBytes: Long = HEADLESS_BUDGET,
    ): Boolean = mutex.withLock {
        withContext(Dispatchers.IO) {
            val dir = feuillet.dir.absolutePath
            val size = EsquisseFiles.readDocSize(dir) ?: run {
                val w = feuillet.meta.widthPx.takeIf { it > 0 } ?: 1920
                val h = feuillet.meta.heightPx.takeIf { it > 0 } ?: 1200
                w to h
            }

            val engine = EsquisseEngine(
                budgetBytes = budgetBytes,
                canvasWidth = size.first,
                canvasHeight = size.second,
                dpPerPx = 1f,
                headless = true,
            )
            if (!engine.isCreated) {
                return@withContext false
            }
            engine.bindGlThread()
            try {
                val openRc = engine.docOpen(dir)
                if (openRc != EsquisseConstants.ES_OK) {
                    return@withContext false
                }
                engine.layerSetGroupHidden(feuillet.meta.layerFolders.groupHiddenLayerIds())
                val side = maxSide.coerceIn(1, THUMB_MAX_SIDE)
                val raw = ByteArray(side * side * 4)
                val dims = engine.renderThumbnail(side, raw) ?: return@withContext false
                val (w, h) = dims
                if (w <= 0 || h <= 0) {
                    return@withContext false
                }

                val bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
                bmp.copyPixelsFromBuffer(ByteBuffer.wrap(raw, 0, w * h * 4))
                val saved = saveThumbnailBitmap(feuillet.thumbFile, bmp)
                bmp.recycle()
                saved
            } catch (t: Throwable) {
                Log.w("ThumbnailService", "Erreur lors de la génération de vignette pour ${feuillet.dir.name}", t)
                false
            } finally {
                try {
                    engine.docClose()
                } catch (_: Throwable) {}
                try {
                    engine.destroy()
                } catch (_: Throwable) {}
            }
        }
    }
}
