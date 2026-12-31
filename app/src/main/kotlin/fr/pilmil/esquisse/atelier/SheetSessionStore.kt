package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.library.LibraryRepository
import fr.pilmil.esquisse.library.SavedView
import fr.pilmil.esquisse.library.SimpleJson
import java.io.File
import java.util.concurrent.ConcurrentHashMap
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.launch

/** Outil et cadrage laissés sur un feuillet ; un champ `null` laisse la valeur par défaut. */
data class SheetSession(
    val brushId: Int?,
    val customBrushId: String?,
    val extendedBrushId: String?,
    val eraser: Boolean,
    val eraserVariantId: Int?,
    val colorArgb: Int?,
    val sizePx: Float?,
    val opacity: Float?,
    val view: SavedView?,
) {
    /**
     * Écarte les brosses disparues depuis la fermeture. Une brosse personnelle retirée laisse son préréglage
     * de base ; un préréglage inconnu emporte aussi la taille et l'opacité qui lui étaient propres.
     */
    fun withKnownBrushes(presetIds: Set<Int>, customIds: Set<String>, extendedIds: Set<String>): SheetSession {
        val brush = brushId?.takeIf { it in presetIds }
        val eraserVariant = eraserVariantId?.takeIf { it in presetIds }
        val toolKnown = if (eraser) eraserVariant != null else brush != null
        return copy(
            brushId = brush,
            customBrushId = customBrushId?.takeIf { it in customIds },
            extendedBrushId = extendedBrushId?.takeIf { it in extendedIds },
            eraserVariantId = eraserVariant,
            sizePx = sizePx.takeIf { toolKnown },
            opacity = opacity.takeIf { toolKnown },
        )
    }
}

/** `sheet-session.json` dans le dossier de chaque feuillet. */
object SheetSessionStore {
    const val FILE = "sheet-session.json"

    /** Sans `equals` : une écriture terminée ne retire que sa propre demande. */
    private class Pending(val session: SheetSession)

    // Un seul écrivain : les sauvegardes d'un même feuillet arrivent sur le disque dans l'ordre demandé.
    @OptIn(ExperimentalCoroutinesApi::class)
    private val writer = CoroutineScope(SupervisorJob() + Dispatchers.IO.limitedParallelism(1))
    private val pending = ConcurrentHashMap<String, Pending>()

    /** Écriture hors du thread appelant ; [read] voit l'état dès le retour. */
    fun save(dir: File, session: SheetSession): Job {
        val request = Pending(session)
        pending[dir.absolutePath] = request
        return writer.launch {
            runCatching { write(dir, session) }
            pending.remove(dir.absolutePath, request)
        }
    }

    /** `null` : rien d'enregistré ou fichier illisible. */
    fun read(dir: File): SheetSession? {
        pending[dir.absolutePath]?.let { return it.session }
        val map = runCatching { SimpleJson.parseObjectOrNull(File(dir, FILE).readText(Charsets.UTF_8)) }
            .getOrNull() ?: return null
        fun number(key: String) = map[key] as? Number
        fun positive(key: String) = number(key)?.toFloat()?.takeIf { it.isFinite() && it > 0f }
        return SheetSession(
            brushId = number("brushId")?.toInt(),
            customBrushId = map["customBrushId"] as? String,
            extendedBrushId = map["extendedBrushId"] as? String,
            eraser = map["eraser"] as? Boolean ?: false,
            eraserVariantId = number("eraserVariantId")?.toInt(),
            colorArgb = number("colorArgb")?.toLong()?.toInt(),
            sizePx = positive("sizePx"),
            opacity = positive("opacity"),
            view = SavedView.fromJson(map),
        )
    }

    fun write(dir: File, session: SheetSession) {
        // Feuillet supprimé entre-temps : ne pas recréer son dossier.
        if (!dir.isDirectory) return
        val fields = linkedMapOf<String, Any?>(
            "brushId" to session.brushId,
            "customBrushId" to session.customBrushId,
            "extendedBrushId" to session.extendedBrushId,
            "eraser" to session.eraser,
            "eraserVariantId" to session.eraserVariantId,
            "colorArgb" to session.colorArgb,
            "sizePx" to session.sizePx?.toDouble(),
            "opacity" to session.opacity?.toDouble(),
        )
        session.view?.let { fields.putAll(it.toJsonFields()) }
        val text = SimpleJson.formatObject(fields.filterValues { it != null })
        LibraryRepository.atomicWriteBytes(File(dir, FILE), text.toByteArray(Charsets.UTF_8))
    }
}
