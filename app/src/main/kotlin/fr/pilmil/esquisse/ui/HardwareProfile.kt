package fr.pilmil.esquisse.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.CapacityProfile
import fr.pilmil.esquisse.engine.DeviceClass
import fr.pilmil.esquisse.engine.DeviceClassifier
import fr.pilmil.esquisse.engine.DeviceProfile
import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.engine.MemoryBudgetResult
import kotlin.math.roundToInt

/** Valeurs montrées par le bloc « Profil matériel » ; [deviceClass] vaut null tant que le classement n'est pas fini. */
internal data class HardwareSummary(
    val deviceClass: DeviceClass?,
    val maxCanvasSide: Int,
    val canvasWidth: Int,
    val canvasHeight: Int,
    val advisedLayers: Int,
    val maxLayers: Int,
    val budgetMib: Int,
    val cacheBudgetMib: Int = 8,
    val maxDrawingHz: Int = 60,
) {
    companion object {
        fun of(deviceClass: DeviceClass?, capacity: CapacityProfile, budget: MemoryBudgetResult): HardwareSummary {
            val perf = DeviceClassifier.profileFor(deviceClass ?: DeviceClass.MODEST)
            return HardwareSummary(
                deviceClass = deviceClass,
                maxCanvasSide = capacity.maxCanvasSide,
                canvasWidth = budget.canvasWidth,
                canvasHeight = budget.canvasHeight,
                advisedLayers = capacity.advisedLayers,
                maxLayers = capacity.maxLayers,
                budgetMib = (budget.totalCeilingBytes / MemoryBudget.MIB).toInt(),
                cacheBudgetMib = (perf.undoRamBytes / MemoryBudget.MIB).toInt(),
                maxDrawingHz = perf.maxDrawingHz.roundToInt(),
            )
        }
    }
}

internal fun deviceClassLabel(deviceClass: DeviceClass?): Int = when (deviceClass) {
    DeviceClass.MODEST -> R.string.hardware_class_modest
    DeviceClass.STANDARD -> R.string.hardware_class_standard
    DeviceClass.POWERFUL -> R.string.hardware_class_powerful
    null -> R.string.hardware_class_pending
}

/** Budget et capacités suivis pendant la session : la valeur prudente d'abord, la définitive dès le classement fini. */
@Composable
internal fun rememberHardwareSummary(): HardwareSummary {
    val context = LocalContext.current
    val metrics = context.resources.displayMetrics
    val deviceClass by DeviceProfile.resolvedClassFlow.collectAsState()
    val capacityFlow = remember(context) { DeviceProfile.sessionCapacityFlow(context) }
    val capacity by capacityFlow.collectAsState(initial = remember(context) { DeviceProfile.sessionCapacity(context) })
    val budget = rememberSessionBudget(metrics.widthPixels, metrics.heightPixels)
    return HardwareSummary.of(deviceClass, capacity, budget)
}

/** Budget des nouveaux feuillets, recalculé quand la classe de l'appareil se précise. */
@Composable
internal fun rememberSessionBudget(widthPx: Int, heightPx: Int): MemoryBudgetResult {
    val context = LocalContext.current
    val w = widthPx.coerceAtLeast(MemoryBudget.FALLBACK_CANVAS_WIDTH)
    val h = heightPx.coerceAtLeast(MemoryBudget.FALLBACK_CANVAS_HEIGHT)
    val initial = remember(context, w, h) { MemoryBudget.measureAndCalculate(context, w, h) }
    val flow = remember(context, w, h) { MemoryBudget.sessionBudgetFlow(context, w, h) }
    val budget by flow.collectAsState(initial = initial)
    return budget
}

/** Bloc lisible « Profil matériel » : ce que l'appareil permet, en clair. */
@Composable
internal fun HardwareProfileBlock(
    modifier: Modifier = Modifier,
    labelColor: Color = EsquisseColors.StudioMutedLight,
    valueColor: Color = EsquisseColors.StudioPaperDefault,
) {
    val summary = rememberHardwareSummary()
    Column(verticalArrangement = Arrangement.spacedBy(6.dp), modifier = modifier.fillMaxWidth()) {
        HardwareRow(stringResource(R.string.hardware_class), stringResource(deviceClassLabel(summary.deviceClass)), labelColor, valueColor)
        HardwareRow(
            stringResource(R.string.hardware_canvas),
            stringResource(R.string.hardware_canvas_value, summary.canvasWidth, summary.canvasHeight),
            labelColor,
            valueColor,
        )
        HardwareRow(
            stringResource(R.string.hardware_layers),
            pluralStringResource(R.plurals.hardware_layers_value, summary.advisedLayers, summary.advisedLayers, summary.maxLayers),
            labelColor,
            valueColor,
        )
        HardwareRow(
            stringResource(R.string.hardware_cache),
            stringResource(R.string.hardware_cache_value, summary.cacheBudgetMib),
            labelColor,
            valueColor,
        )
        HardwareRow(
            stringResource(R.string.hardware_memory),
            stringResource(R.string.hardware_memory_value, summary.budgetMib),
            labelColor,
            valueColor,
        )
        HardwareRow(
            stringResource(R.string.hardware_refresh),
            stringResource(R.string.hardware_refresh_value, summary.maxDrawingHz),
            labelColor,
            valueColor,
        )
        Text(stringResource(R.string.hardware_note), color = labelColor, fontSize = 12.sp)
    }
}

@Composable
private fun HardwareRow(label: String, value: String, labelColor: Color, valueColor: Color) {
    Row(
        horizontalArrangement = Arrangement.spacedBy(12.dp),
        modifier = Modifier.fillMaxWidth().semantics(mergeDescendants = true) {},
    ) {
        Text(label, color = labelColor, fontSize = 12.sp, modifier = Modifier.weight(1f))
        Text(
            value,
            color = valueColor,
            fontFamily = FontFamily.Monospace,
            fontSize = 12.sp,
            modifier = Modifier.weight(1f),
        )
    }
}
