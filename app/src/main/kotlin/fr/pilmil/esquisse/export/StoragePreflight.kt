package fr.pilmil.esquisse.export

import android.os.StatFs
import java.io.File

enum class StorageCheckStatus {
    OK,
    INSUFFICIENT,
    UNAVAILABLE,
}

data class StorageCheckResult(
    val status: StorageCheckStatus,
    val availableBytes: Long?,
    val requiredBytes: Long,
)

/**
 * Contrôle d'espace disque disponible avant une opération lourde (export PDF/PNG par lot, sauvegarde).
 */
object StoragePreflight {

    const val DEFAULT_MARGIN_BYTES = 16L * 1024L * 1024L
    private const val MIN_ESTIMATE_BYTES = 1024L * 1024L
    private val DEFAULT_TEMP_PREFIXES = listOf("batch_", "export_", "tmp_")

    fun evaluate(
        availableBytes: Long?,
        requiredBytes: Long,
        safetyMarginBytes: Long = DEFAULT_MARGIN_BYTES,
    ): StorageCheckResult {
        val safeRequired = requiredBytes.coerceAtLeast(0L)
        val safeMargin = safetyMarginBytes.coerceAtLeast(0L)
        if (availableBytes == null || availableBytes < 0L) {
            return StorageCheckResult(
                status = StorageCheckStatus.UNAVAILABLE,
                availableBytes = null,
                requiredBytes = safeRequired,
            )
        }
        val needed = safeRequired + safeMargin
        val status = if (availableBytes < needed) {
            StorageCheckStatus.INSUFFICIENT
        } else {
            StorageCheckStatus.OK
        }
        return StorageCheckResult(
            status = status,
            availableBytes = availableBytes,
            requiredBytes = safeRequired,
        )
    }

    fun estimateExportBytes(
        widthPx: Int,
        heightPx: Int,
        pageCount: Int = 1,
        bytesPerPixelEstimate: Long = 2L,
    ): Long {
        if (widthPx <= 0 || heightPx <= 0 || pageCount <= 0) return MIN_ESTIMATE_BYTES
        val perPage = widthPx.toLong() * heightPx.toLong() * bytesPerPixelEstimate.coerceAtLeast(1L)
        return (perPage * pageCount.toLong()).coerceAtLeast(MIN_ESTIMATE_BYTES)
    }

    fun availableBytesForDir(dir: File): Long? = try {
        StatFs(dir.absolutePath).availableBytes
    } catch (_: IllegalArgumentException) {
        null
    } catch (_: SecurityException) {
        null
    }

    fun cleanTempFiles(
        cacheDir: File,
        prefixes: List<String> = DEFAULT_TEMP_PREFIXES,
    ): Int {
        if (!cacheDir.isDirectory) return 0
        var deleted = 0
        cacheDir.listFiles()?.forEach { file ->
            if (file.isFile && prefixes.any { file.name.startsWith(it) }) {
                if (file.delete()) deleted++
            }
        }
        return deleted
    }
}
