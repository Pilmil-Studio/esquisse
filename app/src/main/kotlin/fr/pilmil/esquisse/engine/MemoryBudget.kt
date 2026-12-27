package fr.pilmil.esquisse.engine

import android.app.ActivityManager
import android.content.Context
import android.os.Debug
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sqrt

data class MemoryBudgetResult(
    val totalCeilingBytes: Long,
    val engineBudgetBytes: Long,
    val canvasWidth: Int,
    val canvasHeight: Int,
    /** Palier de capacité utilisé pour le calcul ; [RamTier.RAM_2G] (200 Mio) tant qu'il n'est pas précisé. */
    val tier: RamTier = RamTier.RAM_2G,
)

/**
 * Calcul pur du budget mémoire du moteur selon docs/architecture.md §4.3 :
 * `budget = min(plafond du palier, 0,45 × availMem, 0,8 × largeMemoryClass)` moins la base de l'appli
 * et les textures GPU de la toile. Le plafond du palier [RamTier.RAM_2G] (le palier par défaut, celui des
 * tablettes modestes comme la SM-T510) vaut [MAX_BUDGET_BYTES] : 200 Mio, jamais dépassés ; les paliers
 * supérieurs ne s'appliquent que si l'appelant les demande (voir [RamTier.forDevice]).
 */
object MemoryBudget {
    const val MIB: Long = 1024L * 1024L
    const val MAX_BUDGET_BYTES: Long = 200L * MIB
    const val DEFAULT_APP_BASELINE_BYTES: Long = 60L * MIB
    const val MIN_ENGINE_BUDGET_BYTES: Long = 8L * MIB

    /** Réserve du moteur exigée pour proposer une toile plus grande que [DEFAULT_CANVAS_SIZE]. */
    const val HD_MIN_ENGINE_BUDGET_BYTES: Long = 48L * MIB
    const val DEFAULT_CANVAS_SIZE: Int = 2048
    const val FALLBACK_CANVAS_WIDTH: Int = 1920
    const val FALLBACK_CANVAS_HEIGHT: Int = 1200

    private const val AVAIL_MEM_FACTOR = 0.45
    private const val LARGE_CLASS_FACTOR = 0.80
    private const val GPU_OVERHEAD_BYTES: Long = 8L * MIB
    private const val DISPLAY_BUFFERS_BYTES: Long = 28L * MIB

    fun gpuTextureBytesForCanvas(width: Int, height: Int): Long {
        val pixels = width.toLong().coerceAtLeast(1L) * height.toLong().coerceAtLeast(1L)
        // below (4) + above (4) + active (4) + wet 16-bit (2) = 14 octets/pixel + PBO/travail/brosses
        return pixels * 14L + GPU_OVERHEAD_BYTES
    }

    fun calculate(
        availMemBytes: Long,
        largeMemoryClassMb: Int,
        appBaselineBytes: Long = DEFAULT_APP_BASELINE_BYTES,
        fallbackWidth: Int = FALLBACK_CANVAS_WIDTH,
        fallbackHeight: Int = FALLBACK_CANVAS_HEIGHT,
        tier: RamTier = RamTier.RAM_2G,
    ): MemoryBudgetResult {
        val safeAvail = availMemBytes.coerceAtLeast(0L)
        val safeLargeBytes = largeMemoryClassMb.coerceAtLeast(16).toLong() * MIB

        val availCap = (safeAvail.toDouble() * AVAIL_MEM_FACTOR).toLong()
        val largeCap = (safeLargeBytes.toDouble() * LARGE_CLASS_FACTOR).toLong()
        val totalCeiling = min(tier.maxBudgetBytes, min(availCap, largeCap))

        val remainingAfterApp = (totalCeiling - appBaselineBytes.coerceAtLeast(0L) - DISPLAY_BUFFERS_BYTES)
            .coerceAtLeast(0L)

        // Plus grande toile du palier dont les textures GPU laissent une réserve suffisante au moteur.
        val side = tier.canvasSides.firstOrNull { candidate ->
            val minEngine = if (candidate > DEFAULT_CANVAS_SIZE) HD_MIN_ENGINE_BUDGET_BYTES else MIN_ENGINE_BUDGET_BYTES
            remainingAfterApp >= gpuTextureBytesForCanvas(candidate, candidate) + minEngine
        }

        val canvasW = side ?: fallbackWidth.coerceAtLeast(256)
        val canvasH = side ?: fallbackHeight.coerceAtLeast(256)
        val gpuBytes = gpuTextureBytesForCanvas(canvasW, canvasH)

        val engineBudget = (remainingAfterApp - gpuBytes).coerceAtLeast(MIN_ENGINE_BUDGET_BYTES)

        return MemoryBudgetResult(
            totalCeilingBytes = totalCeiling,
            engineBudgetBytes = engineBudget,
            canvasWidth = canvasW,
            canvasHeight = canvasH,
            tier = tier,
        )
    }

    fun measureAndCalculate(
        context: Context,
        screenWidthPx: Int = FALLBACK_CANVAS_WIDTH,
        screenHeightPx: Int = FALLBACK_CANVAS_HEIGHT,
        deviceClass: DeviceClass? = DeviceProfile.resolvedClass(),
    ): MemoryBudgetResult {
        val am = context.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager
        val memInfo = ActivityManager.MemoryInfo()
        am?.getMemoryInfo(memInfo)

        val largeClassMb = am?.largeMemoryClass ?: 256
        val availMem = if (memInfo.availMem > 0L) memInfo.availMem else 512L * MIB

        val runtime = Runtime.getRuntime()
        val javaUsed = (runtime.totalMemory() - runtime.freeMemory()).coerceAtLeast(0L)
        val nativeUsed = Debug.getNativeHeapAllocatedSize().coerceAtLeast(0L)
        val measuredBaseline = (javaUsed + nativeUsed).coerceAtLeast(DEFAULT_APP_BASELINE_BYTES)

        return calculate(
            availMemBytes = availMem,
            largeMemoryClassMb = largeClassMb,
            appBaselineBytes = measuredBaseline,
            fallbackWidth = screenWidthPx,
            fallbackHeight = screenHeightPx,
            tier = RamTier.forDevice(memInfo.totalMem, deviceClass),
        )
    }

    /**
     * Budget de la session, recalculé quand la classe de l'appareil est connue. Seul un nouveau feuillet doit suivre
     * la nouvelle valeur : la toile ouverte garde le budget de sa création. Le palier 2 Go reste à [MAX_BUDGET_BYTES]
     * quelle que soit la classe (voir [RamTier.forDevice]).
     */
    fun sessionBudgetFlow(
        context: Context,
        screenWidthPx: Int = FALLBACK_CANVAS_WIDTH,
        screenHeightPx: Int = FALLBACK_CANVAS_HEIGHT,
    ): Flow<MemoryBudgetResult> {
        val app = context.applicationContext
        return DeviceProfile.resolvedClassFlow
            .map { measureAndCalculate(app, screenWidthPx, screenHeightPx, it) }
            .distinctUntilChanged()
    }

    /**
     * Calcule la taille par défaut d'un nouveau feuillet : résolution de l'écran en portrait,
     * plafonnée selon le budget mémoire disponible.
     */
    fun defaultPortraitCanvasSize(
        budget: MemoryBudgetResult,
        screenWidthPx: Int,
        screenHeightPx: Int,
    ): Pair<Int, Int> {
        val rawW = min(screenWidthPx, screenHeightPx).coerceAtLeast(256)
        val rawH = max(screenWidthPx, screenHeightPx).coerceAtLeast(256)
        return clampDimensionsToBudget(rawW, rawH, budget)
    }

    fun clampDimensionsToBudget(
        requestedWidth: Int,
        requestedHeight: Int,
        budget: MemoryBudgetResult,
    ): Pair<Int, Int> {
        val w = requestedWidth.coerceAtLeast(256)
        val h = requestedHeight.coerceAtLeast(256)
        val maxSide = max(budget.canvasWidth, budget.canvasHeight).coerceAtLeast(256)
        val maxPixels = budget.canvasWidth.toDouble() * budget.canvasHeight.toDouble()

        val sideScale = min(1.0, maxSide.toDouble() / max(w, h).toDouble())
        val areaScale = min(1.0, sqrt(maxPixels / (w.toDouble() * h.toDouble())))
        val scale = min(sideScale, areaScale)
        if (scale >= 1.0) return w to h

        val scaledW = ((w * scale).roundToInt() / 8 * 8).coerceAtLeast(256)
        val scaledH = ((h * scale).roundToInt() / 8 * 8).coerceAtLeast(256)
        return scaledW to scaledH
    }
}
