package fr.pilmil.esquisse.reference

import fr.pilmil.esquisse.library.SimpleJson
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import java.io.File

/**
 * Coordination des fichiers de référence d'un feuillet, hors de la durée de vie de l'écran. Les écritures de
 * `meta.json` et les nettoyages passent par une même file, dans l'ordre ; un fichier en cours d'import est réservé
 * jusqu'à l'écriture qui le cite. Le nettoyage ne se fie qu'à `meta.json`.
 */
object ReferenceFiles {
    private const val META_FILE = "meta.json"

    @OptIn(ExperimentalCoroutinesApi::class)
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO.limitedParallelism(1))
    private val reserved = HashMap<String, MutableSet<String>>()
    private val cleanups = HashMap<String, Job>()

    /** Réserve un emplacement libre pour un import ; null quand la planche est pleine. */
    @Synchronized
    fun reserve(feuilletDir: File, images: List<String>): String? {
        val taken = reserved.getOrPut(feuilletDir.path) { HashSet() }
        return ReferenceBoard.freeFile((images + taken).distinct())?.also { taken += it }
    }

    /** Rend l'emplacement, après les écritures déjà demandées. */
    fun release(feuilletDir: File, name: String): Job = scope.launch { unreserve(feuilletDir, name) }

    @Synchronized
    private fun unreserve(feuilletDir: File, name: String) {
        reserved[feuilletDir.path]?.remove(name)
    }

    /** Écriture des métadonnées, à la suite des précédentes. */
    fun persist(write: () -> Unit): Job = scope.launch { runCatching(write) }

    /** Efface dans [delayMs] les images que le feuillet ne cite plus ; remplace le nettoyage déjà prévu. */
    @Synchronized
    fun cleanupLater(feuilletDir: File, delayMs: Long): Job {
        cleanups.remove(feuilletDir.path)?.cancel()
        return scope.launch {
            delay(delayMs)
            cleanup(feuilletDir)
        }.also { cleanups[feuilletDir.path] = it }
    }

    @Synchronized
    fun cleanup(feuilletDir: File) {
        val kept = citedImages(feuilletDir) ?: return
        ReferenceImageStore.deleteUnused(feuilletDir, kept + reserved[feuilletDir.path].orEmpty())
    }

    /** Images citées par `meta.json` ; null s'il est absent ou illisible (on ne sait alors rien retirer). */
    fun citedImages(feuilletDir: File): List<String>? = runCatching {
        SimpleJson.parseObjectOrNull(File(feuilletDir, META_FILE).readText())
            ?.let { ReferenceState.fromJson(it)?.images.orEmpty() }
    }.getOrNull()
}
