package fr.pilmil.esquisse.ui

import android.app.ActivityManager
import android.content.Context
import android.os.Build

/**
 * Construit un résumé technique local (sans donnée personnelle ni réseau) pour le support hors ligne.
 */
object DiagnosticReport {
    private const val MIB = 1024L * 1024L

    fun build(
        appVersion: String,
        versionCode: Int,
        deviceModel: String,
        androidRelease: String,
        sdkInt: Int,
        totalRamMib: Long,
        deviceClassLabel: String,
        canvasWidth: Int,
        canvasHeight: Int,
        budgetMib: Int,
        advisedLayers: Int,
        maxLayers: Int,
    ): String = buildString {
        appendLine("Esquisse $appVersion ($versionCode)")
        appendLine("Device: ${deviceModel.ifBlank { "unknown" }}")
        appendLine("Android: $androidRelease (API $sdkInt)")
        appendLine("RAM: ${totalRamMib} MiB")
        appendLine("Profile: $deviceClassLabel")
        appendLine("Canvas: ${canvasWidth}x$canvasHeight")
        appendLine("Budget: ${budgetMib} MiB ($advisedLayers advised / $maxLayers max layers)")
    }.trimEnd()

    internal fun collect(
        context: Context,
        appVersion: String,
        versionCode: Int,
        deviceClassLabel: String,
        summary: HardwareSummary,
    ): String {
        val am = context.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager
        val memInfo = ActivityManager.MemoryInfo()
        val totalRamMib = if (am != null) {
            am.getMemoryInfo(memInfo)
            memInfo.totalMem / MIB
        } else {
            0L
        }
        val model = "${Build.MANUFACTURER} ${Build.MODEL}".trim()
        return build(
            appVersion = appVersion,
            versionCode = versionCode,
            deviceModel = model,
            androidRelease = Build.VERSION.RELEASE ?: "",
            sdkInt = Build.VERSION.SDK_INT,
            totalRamMib = totalRamMib,
            deviceClassLabel = deviceClassLabel,
            canvasWidth = summary.canvasWidth,
            canvasHeight = summary.canvasHeight,
            budgetMib = summary.budgetMib,
            advisedLayers = summary.advisedLayers,
            maxLayers = summary.maxLayers,
        )
    }
}
