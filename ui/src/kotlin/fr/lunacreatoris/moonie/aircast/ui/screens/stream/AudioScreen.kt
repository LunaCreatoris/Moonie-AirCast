package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import fr.lunacreatoris.moonie.aircast.core.ui.AudioProgress
import fr.lunacreatoris.moonie.aircast.core.ui.AudioUiState
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.LineIcon
import fr.lunacreatoris.moonie.aircast.ui.screens.controls.SymbolIcon
import fr.lunacreatoris.moonie.aircast.ui.screens.controls.SymbolPaths
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlin.coroutines.CoroutineContext

/** Test tags of AirPlay audio. */
object AudioTags {
    const val COVER = "stream-audio-cover"
    const val NO_COVER = "stream-audio-no-cover"
    const val PROGRESS = "stream-audio-progress"
    const val PAUSED = "stream-audio-paused"
}

/**
 * AirPlay audio (AudioOnly.dc.html): the cover art the client sent in a square slot (or a note on the raised
 * slot when there is none), where the sound comes from, the track's title as a heading, artist and album, the
 * track's [progress] in the Moon blue when the client reports it (the state's own by default), and "Paused" with a
 * muted bar while the client paused the track. Nothing takes the focus: playback is controlled from the device.
 */
@Composable
fun AudioScreen(state: AudioUiState, modifier: Modifier = Modifier, progress: AudioProgress? = state.progress) {
    Row(
        modifier
            .fillMaxSize()
            .background(AircastColors.Ground)
            .padding(horizontal = 96.mpx, vertical = 48.mpx),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(72.mpx),
    ) {
        Cover(state.coverArt)
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(16.mpx)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.mpx)) {
                LineIcon(StreamIcons.MUSIC, AircastColors.InkSoft, 22.mpx)
                AircastText(
                    if (state.clientName.isEmpty()) {
                        stringResource(R.string.stream_audio_source_unnamed)
                    } else {
                        stringResource(R.string.stream_audio_source, isolated(state.clientName))
                    },
                    style = AircastType.Detail,
                    color = AircastColors.InkSoft,
                    maxLines = 1,
                )
            }
            AircastText(
                state.title ?: stringResource(R.string.stream_audio_unknown_title),
                style = AircastType.Heading,
                maxLines = 2,
            )
            state.artist?.let {
                AircastText(
                    it,
                    style = AircastType.Lead,
                    color = AircastColors.InkSoft,
                    maxLines = 1,
                )
            }
            state.album?.let {
                AircastText(
                    it,
                    style = AircastType.Body,
                    color = AircastColors.Muted,
                    maxLines = 1,
                )
            }
            if (state.paused) {
                Row(
                    Modifier.padding(top = 16.mpx).testTag(AudioTags.PAUSED),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(8.mpx),
                ) {
                    SymbolIcon(SymbolPaths.PAUSE, AircastColors.InkSoft, 22.mpx)
                    AircastText(stringResource(R.string.stream_audio_paused), style = AircastType.Detail, color = AircastColors.InkSoft)
                }
            }
            if (progress != null) {
                Column(
                    Modifier.padding(top = if (state.paused) 4.mpx else 24.mpx).testTag(AudioTags.PROGRESS),
                    verticalArrangement = Arrangement.spacedBy(10.mpx),
                ) {
                    ProgressBar(progress.fraction, fill = if (state.paused) AircastColors.Muted else AircastColors.Lune)
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                        AircastText(trackTime(progress.positionMs), style = AircastType.MonoSmall, color = AircastColors.Muted)
                        AircastText(trackTime(progress.durationMs), style = AircastType.MonoSmall, color = AircastColors.Muted)
                    }
                }
            }
            AircastText(
                stringResource(R.string.stream_audio_remote_note),
                modifier = Modifier.padding(top = 8.mpx),
                style = AircastType.Detail,
                color = AircastColors.Muted,
            )
        }
    }
}

/**
 * Where the cover is decoded: off the main thread by default, so a large image never stalls the screen. Tests and
 * goldens provide EmptyCoroutineContext, which decodes where the composition's effects run, so the cover is there
 * once the screen is idle.
 */
val LocalCoverDecodeContext = staticCompositionLocalOf<CoroutineContext> { Dispatchers.Default }

/**
 * The 440 px square cover slot: the decoded image cropped to it, or a music note when there is none (or while
 * it decodes: a new cover never shows the previous track's image meanwhile). The same image sent again (equal
 * bytes) keeps the one on screen.
 */
@Composable
private fun Cover(bytes: ByteArray?) {
    val decodeContext = LocalCoverDecodeContext.current
    // A new slot for each new image, made in the composition that sees the new bytes, so no frame shows the old one.
    val decoded = remember(CoverBytes(bytes), decodeContext) { mutableStateOf<ImageBitmap?>(null) }
    LaunchedEffect(decoded) {
        decoded.value = bytes?.let { withContext(decodeContext) { decodeCover(it) } }
    }
    val image = decoded.value
    val description = stringResource(
        if (image != null) R.string.stream_audio_cover_description else R.string.stream_audio_no_cover_description,
    )
    Box(
        Modifier
            .size(440.mpx)
            .clipToBounds()
            .background(AircastColors.Raised)
            .testTag(if (image != null) AudioTags.COVER else AudioTags.NO_COVER)
            .semantics { contentDescription = description },
        contentAlignment = Alignment.Center,
    ) {
        if (image != null) {
            Image(image, contentDescription = null, modifier = Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
        } else {
            LineIcon(StreamIcons.MUSIC, AircastColors.Muted, 120.mpx, strokeWidth = 1.4f)
        }
    }
}

/** The cover's bytes as a key compared by content: a cover sent again as a new array is the same image. */
private class CoverBytes(val bytes: ByteArray?) {
    override fun equals(other: Any?): Boolean =
        other is CoverBytes && (bytes === other.bytes || (bytes != null && other.bytes != null && bytes.contentEquals(other.bytes)))

    override fun hashCode(): Int = bytes?.contentHashCode() ?: 0
}

/** The largest side a decoded cover keeps, in pixels: twice the 440 px slot, enough for any density the TV uses. */
internal const val COVER_MAX_SIDE = 880

/**
 * The encoded cover as an image of at most [maxSide] pixels a side, or null when the bytes are not an image
 * Android can read. The image's size is read first and the decoder subsamples it, so a small file that describes
 * a huge image never allocates its full size.
 */
internal fun decodeCover(bytes: ByteArray, maxSide: Int = COVER_MAX_SIDE): ImageBitmap? {
    if (bytes.isEmpty()) return null
    val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
    val width = bounds.outWidth
    val height = bounds.outHeight
    if (width <= 0 || height <= 0) return null
    var sample = 1
    while (width / sample > maxSide || height / sample > maxSide) sample *= 2
    val decoded = BitmapFactory.decodeByteArray(bytes, 0, bytes.size, BitmapFactory.Options().apply { inSampleSize = sample })
        ?: return null
    return fitWithin(decoded, maxSide).asImageBitmap()
}

// A decoder may subsample less than asked: scale what is still too large the rest of the way.
private fun fitWithin(bitmap: Bitmap, maxSide: Int): Bitmap {
    val side = maxOf(bitmap.width, bitmap.height)
    if (side <= maxSide) return bitmap
    val scaled =
        Bitmap.createScaledBitmap(
            bitmap,
            (bitmap.width.toLong() * maxSide / side).toInt().coerceAtLeast(1),
            (bitmap.height.toLong() * maxSide / side).toInt().coerceAtLeast(1),
            true,
        )
    if (scaled !== bitmap) bitmap.recycle()
    return scaled
}

/** A track time as m:ss (h:mm:ss from one hour); negative times show as 0:00. */
internal fun trackTime(ms: Long): String {
    val total = (ms.coerceAtLeast(0) / 1000)
    val hours = total / 3600
    val minutes = total % 3600 / 60
    val seconds = total % 60
    return if (hours > 0) {
        "%d:%02d:%02d".format(java.util.Locale.ROOT, hours, minutes, seconds)
    } else {
        "%d:%02d".format(java.util.Locale.ROOT, minutes, seconds)
    }
}
