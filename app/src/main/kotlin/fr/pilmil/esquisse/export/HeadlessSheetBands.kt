package fr.pilmil.esquisse.export

import fr.pilmil.esquisse.atelier.DisplayOptions
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.EsquisseFiles
import fr.pilmil.esquisse.library.FeuilletEntry
import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.FeuilletMeta
import fr.pilmil.esquisse.library.SheetOrganizer
import fr.pilmil.esquisse.library.groupHiddenLayerIds
import kotlin.math.roundToInt

/**
 * Feuillet fermé lu par bandes sur un moteur sans écran : ouvert à la première bande, refermé après la dernière.
 * Un seul thread de travail.
 */
class HeadlessSheetBands(private val sheet: FeuilletEntry) : BandSource {
    private val dir = sheet.dir.absolutePath
    private val size = EsquisseFiles.readDocSize(dir)
    override val width: Int get() = size?.first ?: 0
    override val height: Int get() = size?.second ?: 0
    private var engine: EsquisseEngine? = null

    override fun readBand(scale: Float, y0: Int, h: Int, out: ByteArray) {
        val sz = size ?: throw java.io.IOException("Feuillet illisible")
        val e = engine ?: EsquisseEngine(HEADLESS_BUDGET, sz.first, sz.second, 1f, headless = true).also {
            if (!it.isCreated || it.docOpen(dir) != EsquisseConstants.ES_OK) {
                it.destroy()
                throw java.io.IOException("Ouverture du feuillet impossible")
            }
            val meta = sheet.meta
            it.layerSetGroupHidden(meta.layerFolders.groupHiddenLayerIds())
            val paper = ExportPaper.forPdf(meta)
            it.setPresentOptions(paper.paperArgb, paper.grain, false, 0, 0f, 0)
            engine = it
        }
        try {
            val rc = e.exportBand(scale, y0, h, out)
            if (rc < 0) throw java.io.IOException("Lecture de bande impossible ($rc)")
        } catch (t: Throwable) {
            close()
            throw t
        }
        if (y0 + h >= (sz.second * scale).roundToInt().coerceAtLeast(1)) close()
    }

    fun close() {
        engine?.let {
            it.docClose()
            it.destroy()
        }
        engine = null
    }

    companion object {
        const val HEADLESS_BUDGET = 24L * 1024L * 1024L

        /**
         * Feuillets d'un carnet dans l'ordre choisi pour le carnet (tri ou ordre manuel, variantes après leur
         * original) : l'export PDF du carnet suit ce que l'on voit dans la galerie.
         */
        fun orderedSheets(repo: LibraryRepository, carnetId: String): List<FeuilletEntry> {
            val meta = repo.readCarnetMeta(java.io.File(repo.carnetsRoot, carnetId))
            return SheetOrganizer.order(repo.listFeuillets(carnetId), meta.sheetSort, meta.sheetOrder)
        }
    }
}

/**
 * Papier d'un feuillet à l'export : mêmes couleur et grain que l'écran (`AtelierController`), sans les aides
 * d'affichage (niveaux de gris, quadrillage). Une seule règle pour le grain, partagée par tous les exports.
 *
 * - PDF : toujours le papier teinté et grainé, le moteur rendant les bandes avec fond de papier.
 * - PNG avec papier : image opaque, grain compris ; PNG sans papier : transparent, donc aucun grain
 *   (le grain n'existe que dans le fond de papier).
 */
object ExportPaper {
    /** Réglage de présentation envoyé au moteur avant l'export. */
    data class Options(val paperArgb: Int, val grain: Float, val withPaper: Boolean)

    /** Grain du feuillet : valeur enregistrée, ou celle de l'écran par défaut quand rien n'est enregistré (< 0). */
    fun grain(storedGrain: Float): Float =
        if (storedGrain < 0f) DisplayOptions.PAPER_GRAIN else storedGrain.coerceAtMost(1f)

    fun forPdf(meta: FeuilletMeta): Options = Options(meta.paperColorArgb, grain(meta.paperGrain), withPaper = true)

    fun forPng(meta: FeuilletMeta, withPaper: Boolean): Options =
        if (withPaper) Options(meta.paperColorArgb, grain(meta.paperGrain), withPaper = true)
        else Options(meta.paperColorArgb, 0f, withPaper = false)
}
