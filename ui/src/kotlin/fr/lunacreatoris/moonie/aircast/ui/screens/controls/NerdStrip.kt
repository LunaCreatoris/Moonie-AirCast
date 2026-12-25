package fr.lunacreatoris.moonie.aircast.ui.screens.controls

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.clearAndSetSemantics
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.ui.NerdStripUiState
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.FloatingPanel
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.Inks
import fr.lunacreatoris.moonie.aircast.ui.theme.LocalInks
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/*
 * The nerd strip: one line over the mirrored picture, top left at the safe margins, in 18 px mono on a floating
 * panel of the translucent veil, its items 10 px apart and split by muted dots. Video:
 * frame rate (success colour, warning below 50 fps), mini fps graph, format, bit rate, drops, decode time.
 * Audio, when the stream carries it: codec and A/V offset. An audio-only stream (no video part): codec, measured
 * sync error and underruns.
 */

/** Test tag of the strip. */
const val NERD_STRIP_TAG: String = "controls-nerd-strip"

@Composable
fun NerdStrip(state: NerdStripUiState, fpsHistory: FpsHistory, modifier: Modifier = Modifier) {
    val video = state.video
    val audio = state.audio
    val items = buildList<@Composable () -> Unit> {
        if (video != null) {
            add { StripText(stringResource(R.string.controls_fps, ControlsFormat.fps(video.framesPerSecond)), fpsColor(video.smooth, LocalInks.current)) }
            add { FpsGraph(fpsHistory) }
            add { StripText(stringResource(R.string.controls_video_format, video.lines, codecLabel(video.codec))) }
            add { StripText(stringResource(R.string.controls_bitrate, ControlsFormat.megabits(video.bitrateKbps))) }
            val drops = video.framesDropped.coerceIn(0, Int.MAX_VALUE.toLong()).toInt()
            add { StripText(pluralStringResource(R.plurals.controls_drops, drops, drops)) }
            add { StripText(stringResource(R.string.controls_decode, ControlsFormat.millis(video.decodeLatencyMs))) }
        }
        if (audio != null && video != null) {
            add { StripText(audio.codec) }
            add { StripText(stringResource(R.string.controls_av_short, ControlsFormat.syncShort(audio.avOffsetMs))) }
        } else if (audio != null) {
            add { StripText(audio.codec) }
            add { StripText(stringResource(R.string.controls_sync_error, ControlsFormat.signedMillis(audio.syncErrorMs))) }
            val underruns = audio.underruns.coerceIn(0, Int.MAX_VALUE.toLong()).toInt()
            add { StripText(pluralStringResource(R.plurals.controls_underruns, underruns, underruns)) }
        }
    }
    if (items.isEmpty()) return
    FloatingPanel(modifier.testTag(NERD_STRIP_TAG), background = AircastColors.Veil) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.mpx)) {
            items.forEachIndexed { index, item ->
                // No dot between the frame rate and its graph: the graph belongs to the figure.
                if (index > 0 && !(video != null && index == 1)) StripText("\u00b7", LocalInks.current.muted)
                item()
            }
        }
    }
}

@Composable
private fun StripText(text: String, color: Color = LocalInks.current.soft) {
    AircastText(text, style = AircastType.MonoDetail, color = color, maxLines = 1)
}

private fun fpsColor(smooth: Boolean, inks: Inks): Color = if (smooth) inks.success else inks.warning

@Composable
private fun codecLabel(codec: VideoCodec): String = when (codec) {
    VideoCodec.H264 -> stringResource(R.string.controls_codec_h264)
    VideoCodec.H265 -> stringResource(R.string.controls_codec_h265)
}

/** The mini fps graph: [FpsHistory.BARS] bars 2 px wide, 1 px apart, 16 px high (the strip's text), newest on the right. */
@Composable
private fun FpsGraph(history: FpsHistory) {
    Row(
        Modifier.height(16.mpx).clearAndSetSemantics {},
        horizontalArrangement = Arrangement.spacedBy(1.mpx),
        verticalAlignment = Alignment.Bottom,
    ) {
        val inks = LocalInks.current
        val samples = history.samples
        val missing = (history.capacity - samples.size).coerceAtLeast(0)
        repeat(missing) { Box(Modifier.width(2.mpx).fillMaxHeight()) }
        for (fps in samples) {
            Box(
                Modifier
                    .width(2.mpx)
                    .fillMaxHeight(FpsHistory.barFraction(fps))
                    .background(fpsColor(ControlsFormat.smooth(fps), inks)),
            )
        }
    }
}
