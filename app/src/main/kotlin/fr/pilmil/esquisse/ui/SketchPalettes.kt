package fr.pilmil.esquisse.ui

import android.content.Context
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.res.stringResource
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AtelierController
import fr.pilmil.esquisse.atelier.FlatSwatch
import fr.pilmil.esquisse.canvas.EsquisseCanvasView
import fr.pilmil.esquisse.color.GplPalette
import fr.pilmil.esquisse.color.UserPalette
import fr.pilmil.esquisse.color.UserPalettesStore
import fr.pilmil.esquisse.color.dominantColors
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.util.Locale

/** Palettes personnelles : lecture, modifications, import et export GPL. */
@Composable
internal fun rememberSketchPalettes(
    context: Context,
    scope: CoroutineScope,
    canvasView: EsquisseCanvasView,
    controller: AtelierController,
    feedback: FeedbackState,
    showToast: (String) -> Unit,
    pickedFlatSwatch: MutableState<Pair<FlatSwatch, Int>?>,
): Triple<List<UserPalette>, Boolean, UserPaletteActions> {
    // --- Palettes personnelles ---
    val userPalettesStore = remember(context) { UserPalettesStore(File(context.filesDir, "palettes.json")) }
    var userPalettes by remember { mutableStateOf<List<UserPalette>>(emptyList()) }
    var deletedPalette by remember { mutableStateOf<Pair<UserPalette, Int>?>(null) }
    var pendingExportPaletteId by remember { mutableStateOf<String?>(null) }
    val msgPaletteEmptyDrawing = stringResource(R.string.palette_empty_drawing)
    val msgPaletteUnreadable = stringResource(R.string.palette_unreadable)
    val msgPaletteDrawingName = stringResource(R.string.palette_drawing_name)

    LaunchedEffect(userPalettesStore) {
        userPalettes = withContext(Dispatchers.IO) {
            runCatching { userPalettesStore.load() }.getOrDefault(emptyList())
        }
    }
    LaunchedEffect(controller, userPalettes) {
        controller.refreshFlatSwatches(userPalettes)
    }
    LaunchedEffect(deletedPalette) {
        if (deletedPalette != null) {
            delay(5000L)
            deletedPalette = null
        }
    }

    fun mutatePalettes(block: () -> List<UserPalette>) {
        scope.launch {
            runCatching {
                withContext(Dispatchers.IO) { block() }
            }.onSuccess { updated ->
                userPalettes = updated
            }.onFailure { err ->
                showToast(err.localizedMessage ?: msgPaletteUnreadable)
            }
        }
    }

    val gplImporter = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val parsed = withContext(Dispatchers.IO) {
                runCatching {
                    context.contentResolver.openInputStream(uri)?.use { stream ->
                        GplPalette.parse(stream.bufferedReader(Charsets.UTF_8).readLines())
                    }
                }.getOrNull()
            }
            if (parsed == null || parsed.entries.isEmpty()) {
                showToast(msgPaletteUnreadable)
                return@launch
            }
            mutatePalettes {
                userPalettesStore.createWithColors(parsed.name, parsed.entries.map { it.argb })
            }
        }
    }

    val gplExporter = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("text/plain")) { uri ->
        val exportId = pendingExportPaletteId
        pendingExportPaletteId = null
        if (uri == null || exportId == null) return@rememberLauncherForActivityResult
        val palette = userPalettes.find { it.id == exportId }
            ?: return@rememberLauncherForActivityResult
        val entries = palette.colors.map { argb ->
            val r = (argb shr 16) and 0xFF
            val g = (argb shr 8) and 0xFF
            val b = argb and 0xFF
            val hex = String.format(Locale.ROOT, "#%02X%02X%02X", r, g, b)
            GplPalette.GplEntry(r = r, g = g, b = b, name = hex)
        }
        val gpl = GplPalette(name = palette.name, columns = 0, entries = entries)
        scope.launch {
            runCatching {
                withContext(Dispatchers.IO) {
                    context.contentResolver.openOutputStream(uri)?.use { out ->
                        out.write(GplPalette.format(gpl).toByteArray(Charsets.UTF_8))
                    }
                }
            }.onFailure { err ->
                showToast(err.localizedMessage ?: msgPaletteUnreadable)
            }
        }
    }

    val msgPaletteArranged = stringResource(R.string.fb_palette_arranged)
    val msgPaletteDuplicated = stringResource(R.string.fb_palette_duplicated)
    val msgCopySuffix = stringResource(R.string.copy_suffix)
    val paletteActions = UserPaletteActions(
        onPickSwatch = { palette, swatch, argb ->
            pickedFlatSwatch.value = fr.pilmil.esquisse.atelier.FlatSwatch(palette, swatch) to argb
        },
        onReplaceSwatch = { palette, swatch, argb ->
            mutatePalettes { userPalettesStore.replaceColor(palette, swatch, argb) }
        },
        onCreate = {
            val defaultName = context.getString(R.string.palette_default_name, userPalettes.size + 1)
            mutatePalettes { userPalettesStore.create(defaultName) }
        },
        onRename = { id, name ->
            mutatePalettes { userPalettesStore.rename(id, name) }
        },
        onDelete = { id ->
            val idx = userPalettes.indexOfFirst { it.id == id }
            if (idx >= 0) {
                deletedPalette = userPalettes[idx] to idx
            }
            mutatePalettes { userPalettesStore.delete(id) }
        },
        onAddColor = { id, argb ->
            mutatePalettes { userPalettesStore.addColor(id, argb) }
        },
        onRemoveColor = { id, index ->
            mutatePalettes { userPalettesStore.removeColor(id, index) }
        },
        onMoveColor = { id, from, to ->
            mutatePalettes { userPalettesStore.moveColor(id, from, to) }
        },
        onArrange = { id, mode ->
            mutatePalettes { userPalettesStore.arrange(id, mode) }
            feedback.show(msgPaletteArranged, FeedbackKind.SUCCESS)
        },
        onDuplicate = { id ->
            mutatePalettes { userPalettesStore.duplicate(id, msgCopySuffix) }
            feedback.show(msgPaletteDuplicated, FeedbackKind.SUCCESS)
        },
        onFromDrawing = {
            canvasView.captureThumbnail(256) { bmp ->
                if (bmp == null || bmp.width <= 0 || bmp.height <= 0) {
                    showToast(msgPaletteEmptyDrawing)
                    return@captureThumbnail
                }
                val w = bmp.width
                val h = bmp.height
                scope.launch {
                    val colors = withContext(Dispatchers.Default) {
                        val pixels = IntArray(w * h)
                        bmp.getPixels(pixels, 0, w, 0, 0, w, h)
                        val bytes = ByteArray(w * h * 4)
                        for (i in pixels.indices) {
                            val p = pixels[i]
                            val off = i * 4
                            bytes[off] = ((p shr 16) and 0xFF).toByte()
                            bytes[off + 1] = ((p shr 8) and 0xFF).toByte()
                            bytes[off + 2] = (p and 0xFF).toByte()
                            bytes[off + 3] = ((p ushr 24) and 0xFF).toByte()
                        }
                        dominantColors(bytes, w, h, 12)
                    }
                    if (colors.isEmpty()) {
                        showToast(msgPaletteEmptyDrawing)
                        return@launch
                    }
                    mutatePalettes {
                        userPalettesStore.createWithColors(msgPaletteDrawingName, colors)
                    }
                }
            }
        },
        onImportGpl = { gplImporter.launch(arrayOf("*/*")) },
        onExportGpl = { id ->
            val palette = userPalettes.find { it.id == id } ?: return@UserPaletteActions
            pendingExportPaletteId = id
            gplExporter.launch("${palette.name}.gpl")
        },
        onUndoDelete = {
            val pending = deletedPalette ?: return@UserPaletteActions
            deletedPalette = null
            mutatePalettes { userPalettesStore.restore(pending.first, pending.second) }
        },
    )
    return Triple(userPalettes, deletedPalette != null, paletteActions)
}
