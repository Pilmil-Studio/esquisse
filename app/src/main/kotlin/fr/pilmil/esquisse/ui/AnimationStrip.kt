package fr.pilmil.esquisse.ui

import android.os.SystemClock
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.sizeIn
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.snapshotFlow
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.atelier.AnimationController
import fr.pilmil.esquisse.atelier.AnimationTiming
import kotlin.math.roundToInt
import kotlinx.coroutines.delay

/**
 * Bandeau d'animation image par image escamotable (spec 08-C) :
 * mutualise l'ergonomie flottante de [HistoryStrip].
 */
@Composable
fun AnimationStrip(
    anim: AnimationController,
    changeTick: () -> Int,
    onExportGif: () -> Unit,
    onExportMp4: () -> Unit,
    onClose: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val frames = anim.frames()
    var previewBmp by remember { mutableStateOf<android.graphics.Bitmap?>(null) }

    DisposableEffect(anim) {
        onDispose { anim.isPlaying = false }
    }

    LaunchedEffect(anim, changeTick) {
        snapshotFlow(changeTick).collect { anim.invalidateCache() }
    }

    val frameIds = frames.map { it.id }
    val holds = frameIds.map(anim::holdForFrame)
    LaunchedEffect(anim.isPlaying, anim.fps, frameIds, holds) {
        if (!anim.isPlaying || frames.size <= 1) {
            anim.invalidateCache()
            previewBmp = null
            return@LaunchedEffect
        }
        var idx = anim.currentIndex.coerceIn(0, frames.lastIndex)
        anim.invalidateCache()
        val fps = anim.fps
        val startedAt = SystemClock.uptimeMillis()
        var ticks = 0L
        while (anim.isPlaying && frames.isNotEmpty()) {
            val frame = frames[idx]
            previewBmp = anim.getCachedFramePreview(frame.id)
            anim.selectFrame(idx)
            ticks += holds[idx]
            delay((startedAt + AnimationTiming.elapsedMs(ticks, fps) - SystemClock.uptimeMillis()).coerceAtLeast(1L))
            idx = (idx + 1) % frames.size
        }
        previewBmp = null
    }

    Surface(
        color = EsquisseColors.StudioFloatingBg,
        shape = RoundedCornerShape(18.dp),
        modifier = modifier
            .widthIn(max = 700.dp)
            .border(1.dp, EsquisseColors.StudioBorder, RoundedCornerShape(18.dp)),
    ) {
        Column(modifier = Modifier.padding(10.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    stringResource(R.string.anim_header_fmt, anim.currentIndex + 1, frames.size.coerceAtLeast(1), anim.fps),
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 13.sp,
                    modifier = Modifier.weight(1f),
                )
                AtelierChip(stringResource(R.string.anim_close), false) { onClose() }
            }

            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                previewBmp?.let { bmp ->
                    Image(
                        bmp.asImageBitmap(),
                        contentDescription = null,
                        contentScale = ContentScale.Fit,
                        modifier = Modifier
                            .size(72.dp)
                            .clip(RoundedCornerShape(8.dp))
                            .background(Color(0xFFF7F4EE)),
                    )
                }
                LazyRow(
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    modifier = Modifier.weight(1f).heightIn(min = 48.dp),
                ) {
                    itemsIndexed(frames, key = { _, l -> l.id }) { idx, layer ->
                        val selected = idx == anim.currentIndex
                        Box(
                            contentAlignment = Alignment.Center,
                            modifier = Modifier
                                .sizeIn(minWidth = 56.dp, minHeight = 48.dp)
                                .clip(RoundedCornerShape(8.dp))
                                .background(if (selected) EsquisseColors.StudioSelectedBg else Color(0xFF3A3A40))
                                .border(
                                    if (selected) 2.dp else 1.dp,
                                    if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioBorder,
                                    RoundedCornerShape(8.dp),
                                )
                                .selectable(selected, role = Role.Button) { anim.isPlaying = false; anim.selectFrame(idx) },
                        ) {
                            Text(
                                text = "${idx + 1}",
                                color = if (selected) EsquisseColors.StudioAccent else EsquisseColors.StudioPaperDefault,
                                fontSize = 13.sp,
                            )
                        }
                    }
                }
            }

            Slider(
                value = anim.fps.toFloat(),
                onValueChange = { anim.fps = it.roundToInt().coerceIn(AnimationController.MIN_FPS, AnimationController.MAX_FPS) },
                onValueChangeFinished = anim::persistTiming,
                valueRange = AnimationController.MIN_FPS.toFloat()..AnimationController.MAX_FPS.toFloat(),
                colors = studioSliderColors(),
            )

            holds.getOrNull(anim.currentIndex)?.let { hold ->
                Text(
                    stringResource(R.string.anim_hold_fmt, hold),
                    color = EsquisseColors.StudioPaperDefault,
                    fontSize = 13.sp,
                )
                Slider(
                    value = hold.toFloat(),
                    onValueChange = {
                        anim.isPlaying = false
                        anim.setCurrentHold(it.roundToInt())
                    },
                    onValueChangeFinished = anim::persistTiming,
                    valueRange = 1f..AnimationTiming.MAX_HOLD.toFloat(),
                    colors = studioSliderColors(),
                )
            }

            @OptIn(ExperimentalLayoutApi::class)
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                if (frames.size > 1) {
                    AtelierChip(
                        stringResource(if (anim.isPlaying) R.string.history_pause else R.string.history_play),
                        anim.isPlaying,
                    ) { anim.isPlaying = !anim.isPlaying }
                }
                AtelierChip(stringResource(R.string.anim_add_frame), false) { anim.isPlaying = false; anim.addFrame() }
                if (frames.getOrNull(anim.currentIndex)?.isGroup == false) {
                    AtelierChip(stringResource(R.string.anim_link_frame), false) {
                        anim.isPlaying = false
                        anim.addFrame(linked = true)
                    }
                }
                if (anim.currentFrameLinked) {
                    AtelierChip(stringResource(R.string.anim_detach_frame), false) {
                        anim.isPlaying = false
                        anim.detachCurrentFrame()
                    }
                }
                if (frames.size > 1) {
                    AtelierChip(stringResource(R.string.anim_del_frame), false) { anim.isPlaying = false; anim.deleteCurrentFrame() }
                }
                AtelierChip(stringResource(R.string.anim_onion_prev), anim.onionPrev) { anim.toggleOnionPrev() }
                AtelierChip(stringResource(R.string.anim_onion_next), anim.onionNext) { anim.toggleOnionNext() }
                AtelierChip(stringResource(R.string.anim_export_gif), false) { onExportGif() }
                AtelierChip(stringResource(R.string.anim_export_mp4), false) { onExportMp4() }
            }
        }
    }
}
