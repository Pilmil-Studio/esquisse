package fr.pilmil.esquisse.engine

import android.app.ActivityManager
import android.content.Context
import android.os.Build
import fr.pilmil.esquisse.BuildConfig
import fr.pilmil.esquisse.prefs.DeviceClassRecord
import fr.pilmil.esquisse.prefs.UserPreferencesStore
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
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
    val maxDrawingHz: Float = 60f,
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
            workerBuffers = 4, gpuUndoTiles = 32, idleSliceUs = 3000, maxDrawingHz = 60f,
        )
        DeviceClass.STANDARD -> PerfProfile(
            pboRing = 16, readbackPerFrame = 2, readbackHighWater = 128, undoRamBytes = (24L * MIB).toInt(),
            workerBuffers = 8, gpuUndoTiles = 128, idleSliceUs = 4000, maxDrawingHz = 90f,
        )
        DeviceClass.POWERFUL -> PerfProfile(
            pboRing = 32, readbackPerFrame = 4, readbackHighWater = 256, undoRamBytes = (64L * MIB).toInt(),
            workerBuffers = 16, gpuUndoTiles = 512, idleSliceUs = 6000, maxDrawingHz = 144f,
        )
    }

    /** Cadence cible pendant le tracé, plafonnée selon la classe d'appareil (60 Hz sur 2 Go). */
    fun selectDrawingFrameRateHz(deviceClass: DeviceClass, supportedRatesHz: List<Float>): Float {
        val cap = profileFor(deviceClass).maxDrawingHz
        if (cap <= 61f) return 60f
        return supportedRatesHz
            .filter { it.isFinite() && it > 1f && it <= cap + 1f }
            .maxOrNull() ?: 60f
    }

    /** Plus grande fréquence lue (kHz, une valeur par cœur, null si illisible), en MHz ; null si aucune n'est valide. */
    fun maxFreqMhzFromKhz(valuesKhz: List<String?>): Int? =
        valuesKhz.mapNotNull { it?.trim()?.toLongOrNull() }.filter { it > 0L }.maxOrNull()?.let { (it / 1000L).toInt() }

    /** Le classement gardé reste valable tant que ni la version du classement, ni Android, ni l'appli n'ont changé. */
    fun isRecordCurrent(record: DeviceClassRecord?, version: Int, sdkInt: Int, appVersion: String): Boolean =
        record != null && record.version == version && record.sdkInt == sdkInt &&
            record.appVersion == appVersion && DeviceClass.fromId(record.deviceClass) != null
}

/**
 * Paliers de capacité selon la mémoire totale rapportée par Android (inférieure à la mémoire nominale : environ
 * 1,85 Go pour 2 Go annoncés, 3,7 Go pour 4, 5,5 Go pour 6, 7,5 Go pour 8, 11,2 Go pour 12). Orthogonaux à
 * [DeviceClass], qui mesure la vitesse. Le palier [RAM_2G] est celui du repli et de l'appareil témoin : son plafond
 * reste [MemoryBudget.MAX_BUDGET_BYTES] (200 Mio) quoi qu'il arrive.
 *
 * @property minTotalMemMib mémoire totale rapportée à partir de laquelle le palier s'applique.
 * @property maxBudgetBytes plafond du budget mémoire total (appli, textures GPU et moteur).
 * @property canvasSides côtés carrés de toile envisagés, du plus grand au plus petit (voir [MemoryBudget.calculate]).
 * @property maxLayers nombre maximal de calques proposé (contrat pour l'interface ; le moteur n'en impose pas).
 * @property advisedLayers seuil d'avertissement non bloquant, aligné sur `AtelierCapabilities`.
 * @property maxGroupDepth profondeur maximale des groupes de calques imbriqués (évolution 19).
 */
enum class RamTier(
    val id: String,
    val minTotalMemMib: Long,
    val maxBudgetBytes: Long,
    val canvasSides: List<Int>,
    val maxLayers: Int,
    val advisedLayers: Int,
    val maxGroupDepth: Int,
) {
    RAM_2G("2go", 0L, MemoryBudget.MAX_BUDGET_BYTES, listOf(2048), 24, 8, 4),
    RAM_4G("4go", 3_328L, 320L * MemoryBudget.MIB, listOf(3072, 2048), 48, 16, 6),
    RAM_6_8G("6-8go", 5_120L, 512L * MemoryBudget.MIB, listOf(4096, 3072, 2048), 100, 32, 8),
    RAM_12G("12go-plus", 10_240L, 768L * MemoryBudget.MIB, listOf(4096, 3072, 2048), 200, 64, 8);

    /** Plus grande toile carrée que le palier peut proposer (sous réserve du budget réel). */
    val maxCanvasSide: Int get() = canvasSides.first()

    /** Pic des tampons de composition de groupes : un tampon 256×256 RGBA8 par niveau d'imbrication. */
    val groupBufferBytes: Long get() = maxGroupDepth.toLong() * GROUP_TILE_BYTES

    companion object {
        /** 256 × 256 pixels × 4 octets. */
        const val GROUP_TILE_BYTES: Long = 256L * 256L * 4L

        /** Palier selon la seule mémoire ; valeur absente, nulle ou négative : le plus modeste. */
        fun fromTotalMem(totalMemBytes: Long?): RamTier {
            val mib = (totalMemBytes ?: 0L) / MemoryBudget.MIB
            return entries.lastOrNull { mib >= it.minTotalMemMib } ?: RAM_2G
        }

        /**
         * Palier appliqué : celui de la mémoire, ramené à ce que la classe de vitesse autorise. Une classe inconnue
         * ou modeste plafonne à [RAM_4G], standard à [RAM_6_8G] ; seule la classe puissante atteint [RAM_12G].
         */
        fun forDevice(totalMemBytes: Long?, deviceClass: DeviceClass?): RamTier {
            val byMemory = fromTotalMem(totalMemBytes)
            val byClass = when (deviceClass) {
                DeviceClass.POWERFUL -> RAM_12G
                DeviceClass.STANDARD -> RAM_6_8G
                DeviceClass.MODEST, null -> RAM_4G
            }
            return if (byMemory.ordinal <= byClass.ordinal) byMemory else byClass
        }
    }
}

/** Capacités matérielles lues sur l'appareil, faute de quoi les options correspondantes restent fermées. */
data class HardwareFeatures(
    /** L'écran couvre une gamme large (Display P3). */
    val wideColorGamutScreen: Boolean = false,
    /** Le GPU sait dessiner dans une texture RGBA16F (GLES 3.2 déclaré). Vérifié à nouveau à l'init du rendu. */
    val halfFloatRenderable: Boolean = false,
)

/**
 * Ce que l'appareil débloque, calculé sans état ni accès Android. Les valeurs de [RamTier.RAM_2G] sont celles de
 * l'appareil témoin (SM-T510). Les deux drapeaux de couleur disent seulement que l'option peut être proposée à
 * l'utilisateur ; elle n'est jamais activée d'office.
 */
data class CapacityProfile(
    val tier: RamTier,
    val deviceClass: DeviceClass,
    val maxLayers: Int,
    val advisedLayers: Int,
    val maxCanvasSide: Int,
    val maxGroupDepth: Int,
    /** Pic des tampons de groupes à la profondeur maximale. */
    val groupBufferBytes: Long,
    /** Mode couleur étendu 16 bits (RGBA16F) proposable : 6 Go et plus, hors classe modeste, GPU compatible. */
    val extendedColor16Bit: Boolean,
    /** Espace Display P3 proposable : 4 Go et plus, hors classe modeste, écran à gamme large. */
    val displayP3: Boolean,
) {
    fun canAddLayer(currentCount: Int): Boolean = currentCount < maxLayers

    fun allowsGroupDepth(depth: Int): Boolean = depth in 1..maxGroupDepth

    companion object {
        /** Une classe inconnue vaut « modeste » ; une mémoire inconnue vaut le palier le plus bas. */
        fun resolve(
            totalMemBytes: Long?,
            deviceClass: DeviceClass?,
            features: HardwareFeatures = HardwareFeatures(),
        ): CapacityProfile {
            val tier = RamTier.forDevice(totalMemBytes, deviceClass)
            val resolvedClass = deviceClass ?: DeviceClass.MODEST
            val notModest = resolvedClass != DeviceClass.MODEST
            return CapacityProfile(
                tier = tier,
                deviceClass = resolvedClass,
                maxLayers = tier.maxLayers,
                advisedLayers = tier.advisedLayers,
                maxCanvasSide = tier.maxCanvasSide,
                maxGroupDepth = tier.maxGroupDepth,
                groupBufferBytes = tier.groupBufferBytes,
                extendedColor16Bit = notModest && tier >= RamTier.RAM_6_8G && features.halfFloatRenderable,
                displayP3 = notModest && tier >= RamTier.RAM_4G && features.wideColorGamutScreen,
            )
        }
    }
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
    /** `reqGlEsVersion` de GLES 3.2, qui impose les textures RGBA16F dessinables. */
    private const val GLES_3_2 = 0x00030002

    /** À incrémenter si les seuils de [DeviceClassifier] changent : force un nouveau classement. */
    const val CLASS_VERSION = 1

    private val resolvedState = MutableStateFlow<DeviceClass?>(null)
    private val started = java.util.concurrent.atomic.AtomicBoolean(false)

    /**
     * Classe de la session : null pendant le classement, puis une seule valeur définitive (modeste si le classement
     * échoue). Les abonnés l'apprennent dès la fin du banc, sans attendre le lancement suivant.
     */
    val resolvedClassFlow: StateFlow<DeviceClass?> = resolvedState.asStateFlow()

    /** Classe connue pour cette session, ou null si le classement n'est pas fini. */
    fun resolvedClass(): DeviceClass? = resolvedState.value

    internal fun publish(deviceClass: DeviceClass?) {
        resolvedState.value = deviceClass
    }

    /** Classe à appliquer : [forced] (variante « mesure »), sinon la classe connue, sinon modeste. */
    fun sessionClass(forced: DeviceClass? = null): DeviceClass =
        forced ?: resolvedClass() ?: DeviceClass.MODEST

    /**
     * Capacités de l'appareil pour cette session : palier de mémoire, plafonds et options haut de gamme. Calcul
     * léger, refait à chaque appel (la classe peut se préciser après le premier lancement) ; rien n'est persisté.
     */
    fun sessionCapacity(context: Context, forced: DeviceClass? = null): CapacityProfile =
        CapacityProfile.resolve(readTotalMem(context), forced ?: resolvedClass(), readHardwareFeatures(context))

    /** [sessionCapacity] tenu à jour : valeur prudente tout de suite, valeur définitive dès la classe connue. */
    fun sessionCapacityFlow(context: Context): Flow<CapacityProfile> {
        val app = context.applicationContext
        return capacityFlow(readTotalMem(app), readHardwareFeatures(app))
    }

    internal fun capacityFlow(
        totalMemBytes: Long?,
        features: HardwareFeatures = HardwareFeatures(),
        classes: Flow<DeviceClass?> = resolvedClassFlow,
    ): Flow<CapacityProfile> =
        classes.map { CapacityProfile.resolve(totalMemBytes, it, features) }.distinctUntilChanged()

    /** Lance le classement une seule fois, sur un thread de fond de faible priorité. */
    fun startResolve(context: Context) {
        if (!started.compareAndSet(false, true)) return
        val app = context.applicationContext
        Thread({
            runCatching { resolve(app) }
                .onFailure {
                    android.util.Log.w("EsqDiag", "classement de l'appareil impossible : $it")
                    if (resolvedClass() == null) publish(DeviceClass.MODEST)
                }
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
            publish(DeviceClass.fromId(record?.deviceClass))
            return
        }
        val inputs = readInputs(context, DeviceProfileBench.run())
        val deviceClass = DeviceClassifier.classify(inputs)
        publish(deviceClass)
        android.util.Log.i("EsqDiag", "appareil classé ${deviceClass.id} : $inputs")
        runCatching {
            runBlocking {
                store.setDeviceClassRecord(
                    DeviceClassRecord(deviceClass.id, CLASS_VERSION, Build.VERSION.SDK_INT, appVersion),
                )
            }
        }
    }

    private fun readTotalMem(context: Context): Long? = runCatching {
        val am = context.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager
        val info = ActivityManager.MemoryInfo()
        am?.getMemoryInfo(info)
        info.totalMem.takeIf { it > 0L }
    }.getOrNull()

    private fun readHardwareFeatures(context: Context): HardwareFeatures {
        val wideGamut = runCatching { context.resources.configuration.isScreenWideColorGamut }.getOrDefault(false)
        val glEsVersion = runCatching {
            (context.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager)
                ?.deviceConfigurationInfo?.reqGlEsVersion
        }.getOrNull() ?: 0
        return HardwareFeatures(wideColorGamutScreen = wideGamut, halfFloatRenderable = glEsVersion >= GLES_3_2)
    }

    private fun readInputs(context: Context, benchUs: Int?): DeviceInputs {
        val totalMem = readTotalMem(context)
        val cores = runCatching { Runtime.getRuntime().availableProcessors() }.getOrNull()
        val freqs = runCatching {
            File("/sys/devices/system/cpu").listFiles { f -> f.name.matches(Regex("cpu\\d+")) }
                ?.map { runCatching { File(it, "cpufreq/cpuinfo_max_freq").readText() }.getOrNull() }
                ?: emptyList()
        }.getOrDefault(emptyList())
        return DeviceInputs(totalMem, cores, DeviceClassifier.maxFreqMhzFromKhz(freqs), benchUs)
    }
}
