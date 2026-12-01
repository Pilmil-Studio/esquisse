package fr.pilmil.esquisse.engine

import android.app.ActivityManager
import android.content.Context
import android.os.Build
import fr.pilmil.esquisse.BuildConfig
import fr.pilmil.esquisse.prefs.DeviceClassRecord
import fr.pilmil.esquisse.prefs.UserPreferencesStore
import kotlinx.coroutines.runBlocking
import java.io.File

/** Les trois classes d'appareil (évolution 17, phase 1). La plus modeste sert de repli en cas de doute. */
enum class DeviceClass(val id: String) {
    MODEST("modeste"),
    STANDARD("standard"),
    POWERFUL("puissant");

    companion object {
        fun fromId(id: String?): DeviceClass? = entries.firstOrNull { it.id == id?.trim()?.lowercase() }
    }
}

/**
 * Budgets du travail de fond pour une classe. Les six premiers champs vont au moteur (es_perf_profile) ;
 * [idleSliceUs] est la tranche de `engine.idle`. [workerBuffers] et [gpuUndoTiles] n'ont pas d'effet avant les
 * phases 3 et 4.
 */
data class PerfProfile(
    val pboRing: Int,
    val readbackPerFrame: Int,
    val readbackHighWater: Int,
    val undoRamBytes: Int,
    val workerBuffers: Int,
    val gpuUndoTiles: Int,
    val idleSliceUs: Int,
)

/** Mesures d'entrée du classement ; une valeur absente (lecture impossible) vaut « modeste ». */
data class DeviceInputs(
    val totalMemBytes: Long?,
    val cores: Int?,
    val maxFreqMhz: Int?,
    /** Durée de [DeviceProfileBench.TILES] tuiles LZ4, en microsecondes. */
    val benchUs: Int?,
)

/** Classement pur, testable sur JVM. */
object DeviceClassifier {
    private const val MIB: Long = 1024L * 1024L

    // Seuils à ajuster avec la mesure de la phase 0 (SM-T510 : 2 Go, 8 × A53 à 1,6 GHz). La mémoire totale rapportée
    // par Android est inférieure à la mémoire nominale (6 Go annoncés, environ 5,5 Go rapportés).
    const val POWERFUL_MIN_MEM_MIB = 5L * 1024L
    const val POWERFUL_MIN_CORES = 8
    const val POWERFUL_MIN_FREQ_MHZ = 2400
    const val POWERFUL_MAX_BENCH_US = 3_000
    const val STANDARD_MIN_MEM_MIB = 3L * 1024L
    const val STANDARD_MIN_CORES = 6
    const val STANDARD_MIN_FREQ_MHZ = 2000
    const val STANDARD_MAX_BENCH_US = 8_000

    fun classify(inputs: DeviceInputs): DeviceClass {
        val mem = inputs.totalMemBytes?.takeIf { it > 0L } ?: return DeviceClass.MODEST
        val cores = inputs.cores?.takeIf { it > 0 } ?: return DeviceClass.MODEST
        val freq = inputs.maxFreqMhz?.takeIf { it > 0 } ?: return DeviceClass.MODEST
        val bench = inputs.benchUs?.takeIf { it > 0 } ?: return DeviceClass.MODEST
        val memMib = mem / MIB
        return when {
            memMib >= POWERFUL_MIN_MEM_MIB && cores >= POWERFUL_MIN_CORES &&
                freq >= POWERFUL_MIN_FREQ_MHZ && bench <= POWERFUL_MAX_BENCH_US -> DeviceClass.POWERFUL
            memMib >= STANDARD_MIN_MEM_MIB && cores >= STANDARD_MIN_CORES &&
                freq >= STANDARD_MIN_FREQ_MHZ && bench <= STANDARD_MAX_BENCH_US -> DeviceClass.STANDARD
            else -> DeviceClass.MODEST
        }
    }

    fun profileFor(deviceClass: DeviceClass): PerfProfile = when (deviceClass) {
        DeviceClass.MODEST -> PerfProfile(
            pboRing = 8, readbackPerFrame = 1, readbackHighWater = 64, undoRamBytes = (8L * MIB).toInt(),
            workerBuffers = 4, gpuUndoTiles = 32, idleSliceUs = 3000,
        )
        DeviceClass.STANDARD -> PerfProfile(
            pboRing = 16, readbackPerFrame = 2, readbackHighWater = 128, undoRamBytes = (24L * MIB).toInt(),
            workerBuffers = 8, gpuUndoTiles = 128, idleSliceUs = 4000,
        )
        DeviceClass.POWERFUL -> PerfProfile(
            pboRing = 32, readbackPerFrame = 4, readbackHighWater = 256, undoRamBytes = (64L * MIB).toInt(),
            workerBuffers = 16, gpuUndoTiles = 512, idleSliceUs = 6000,
        )
    }

    /** Plus grande fréquence lue (kHz, une valeur par cœur, null si illisible), en MHz ; null si aucune n'est valide. */
    fun maxFreqMhzFromKhz(valuesKhz: List<String?>): Int? =
        valuesKhz.mapNotNull { it?.trim()?.toLongOrNull() }.filter { it > 0L }.maxOrNull()?.let { (it / 1000L).toInt() }

    /** Le classement gardé reste valable tant que ni la version du classement, ni Android, ni l'appli n'ont changé. */
    fun isRecordCurrent(record: DeviceClassRecord?, version: Int, sdkInt: Int, appVersion: String): Boolean =
        record != null && record.version == version && record.sdkInt == sdkInt &&
            record.appVersion == appVersion && DeviceClass.fromId(record.deviceClass) != null
}

/** Micro-banc LZ4 du moteur (sans moteur ni handle). */
object DeviceProfileBench {
    const val TILES = 4

    init {
        System.loadLibrary("esquisse")
    }

    private external fun nativeBenchLz4(tiles: Int): Int

    /** Meilleure de trois passes de [TILES] tuiles, en microsecondes ; null si le banc échoue. */
    fun run(): Int? = runCatching {
        (0 until 3).map { nativeBenchLz4(TILES) }.filter { it > 0 }.minOrNull()
    }.getOrNull()
}

/**
 * Classe de l'appareil pour cette session : calculée une fois sur un thread de fond (banc compris), gardée dans les
 * préférences. Tant qu'elle n'est pas connue (premier lancement, banc en cours), la classe modeste s'applique.
 */
object DeviceProfile {
    /** À incrémenter si les seuils de [DeviceClassifier] changent : force un nouveau classement. */
    const val CLASS_VERSION = 1

    @Volatile
    private var resolved: DeviceClass? = null
    private val started = java.util.concurrent.atomic.AtomicBoolean(false)

    /** Classe connue pour cette session, ou null si le classement n'est pas fini. */
    fun resolvedClass(): DeviceClass? = resolved

    /** Classe à appliquer : [forced] (variante « mesure »), sinon la classe connue, sinon modeste. */
    fun sessionClass(forced: DeviceClass? = null): DeviceClass =
        forced ?: resolved ?: DeviceClass.MODEST

    /** Lance le classement une seule fois, sur un thread de fond de faible priorité. */
    fun startResolve(context: Context) {
        if (!started.compareAndSet(false, true)) return
        val app = context.applicationContext
        Thread({
            runCatching { resolve(app) }
                .onFailure { android.util.Log.w("EsqDiag", "classement de l'appareil impossible : $it") }
        }, "esq-device-profile").apply {
            priority = Thread.MIN_PRIORITY
            isDaemon = true
            start()
        }
    }

    private fun resolve(context: Context) {
        val store = UserPreferencesStore(context)
        val appVersion = BuildConfig.VERSION_NAME
        val record = runCatching { runBlocking { store.deviceClassRecord() } }.getOrNull()
        if (DeviceClassifier.isRecordCurrent(record, CLASS_VERSION, Build.VERSION.SDK_INT, appVersion)) {
            resolved = DeviceClass.fromId(record?.deviceClass)
            return
        }
        val inputs = readInputs(context, DeviceProfileBench.run())
        val deviceClass = DeviceClassifier.classify(inputs)
        resolved = deviceClass
        android.util.Log.i("EsqDiag", "appareil classé ${deviceClass.id} : $inputs")
        runCatching {
            runBlocking {
                store.setDeviceClassRecord(
                    DeviceClassRecord(deviceClass.id, CLASS_VERSION, Build.VERSION.SDK_INT, appVersion),
                )
            }
        }
    }

    private fun readInputs(context: Context, benchUs: Int?): DeviceInputs {
        val totalMem = runCatching {
            val am = context.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager
            val info = ActivityManager.MemoryInfo()
            am?.getMemoryInfo(info)
            info.totalMem.takeIf { it > 0L }
        }.getOrNull()
        val cores = runCatching { Runtime.getRuntime().availableProcessors() }.getOrNull()
        val freqs = runCatching {
            File("/sys/devices/system/cpu").listFiles { f -> f.name.matches(Regex("cpu\\d+")) }
                ?.map { runCatching { File(it, "cpufreq/cpuinfo_max_freq").readText() }.getOrNull() }
                ?: emptyList()
        }.getOrDefault(emptyList())
        return DeviceInputs(totalMem, cores, DeviceClassifier.maxFreqMhzFromKhz(freqs), benchUs)
    }
}
