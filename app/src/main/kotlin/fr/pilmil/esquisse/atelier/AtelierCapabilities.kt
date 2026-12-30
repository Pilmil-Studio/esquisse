package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.engine.DeviceClass
import fr.pilmil.esquisse.engine.DeviceClassifier
import fr.pilmil.esquisse.engine.DeviceProfile
import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import fr.pilmil.esquisse.engine.RamTier
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlin.math.roundToInt

/** Préréglage de toile haute définition ; [id] sert de clé stable côté interface. */
enum class HighDefPreset(val id: String, val width: Int, val height: Int) {
    A4_300DPI("a4_300", 2480, 3508),
    SQUARE_4096("square_4096", 4096, 4096),
}

/**
 * Ce que l'Atelier propose selon l'appareil : calculé à partir de la classe d'appareil et du budget mémoire, sans état
 * ni accès Android. [flow] le tient à jour quand la classe se précise pendant la première session.
 */
data class AtelierCapabilities(
    val deviceClass: DeviceClass,
    /** Au-delà, un avertissement non bloquant est affiché : l'ajout de calques reste possible. */
    val advisedLayerCount: Int,
    /** Préréglages haute définition que le budget autorise tels quels (sans réduction). */
    val highDefPresets: List<HighDefPreset>,
    /** Budget du cache d'historique en Mio pour cette classe. */
    val cacheBudgetMib: Int = (DeviceClassifier.profileFor(deviceClass).undoRamBytes / MemoryBudget.MIB).toInt(),
    /** Cadence maximale cible (Hz) pendant le tracé. */
    val maxDrawingHz: Int = DeviceClassifier.profileFor(deviceClass).maxDrawingHz.roundToInt(),
) {
    val isModestDevice: Boolean get() = deviceClass == DeviceClass.MODEST

    fun shouldWarnLayerCount(layerCount: Int): Boolean = layerCount > advisedLayerCount

    companion object {
        const val ADVISED_LAYERS_MODEST = 8
        const val ADVISED_LAYERS_STANDARD = 16
        const val ADVISED_LAYERS_POWERFUL = 32
        const val ADVISED_LAYERS_ULTRA = 64

        fun advisedLayerCount(deviceClass: DeviceClass, tier: RamTier = RamTier.RAM_2G): Int = when {
            deviceClass == DeviceClass.POWERFUL && tier == RamTier.RAM_12G -> ADVISED_LAYERS_ULTRA
            deviceClass == DeviceClass.POWERFUL -> ADVISED_LAYERS_POWERFUL
            deviceClass == DeviceClass.STANDARD -> ADVISED_LAYERS_STANDARD
            else -> ADVISED_LAYERS_MODEST
        }

        /** Un préréglage n'est proposé que si [MemoryBudget.clampDimensionsToBudget] le laisse intact. */
        fun fitsBudget(width: Int, height: Int, budget: MemoryBudgetResult): Boolean =
            MemoryBudget.clampDimensionsToBudget(width, height, budget) == (width to height)

        fun of(deviceClass: DeviceClass, budget: MemoryBudgetResult): AtelierCapabilities {
            val perf = DeviceClassifier.profileFor(deviceClass)
            return AtelierCapabilities(
                deviceClass = deviceClass,
                advisedLayerCount = advisedLayerCount(deviceClass, budget.tier),
                highDefPresets = HighDefPreset.entries.filter {
                    deviceClass != DeviceClass.MODEST && fitsBudget(it.width, it.height, budget)
                },
                cacheBudgetMib = (perf.undoRamBytes / MemoryBudget.MIB).toInt(),
                maxDrawingHz = perf.maxDrawingHz.roundToInt(),
            )
        }

        /** Modeste tant que la classe est inconnue, puis la valeur réelle dès la fin du classement. */
        fun flow(
            budgets: Flow<MemoryBudgetResult>,
            classes: Flow<DeviceClass?> = DeviceProfile.resolvedClassFlow,
        ): Flow<AtelierCapabilities> =
            combine(classes, budgets) { deviceClass, budget -> of(deviceClass ?: DeviceClass.MODEST, budget) }
                .distinctUntilChanged()
    }
}
