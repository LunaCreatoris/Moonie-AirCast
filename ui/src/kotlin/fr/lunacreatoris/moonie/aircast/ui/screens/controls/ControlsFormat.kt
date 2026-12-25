package fr.lunacreatoris.moonie.aircast.ui.screens.controls

import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import java.util.Locale

/*
 * Pure formatting of the in-stream controls' figures. Numbers are always written with Locale.ROOT, so a golden
 * never depends on the machine's locale; the words around them come from string resources.
 */

/** Which way the A/V offset leans, for the quick menu's hint line. */
enum class SyncLean {
    /** Positive offset: the sound plays after the picture. */
    SoundLater,

    /** Negative offset: the picture plays after the sound. */
    PictureLater,

    /** Zero. */
    InSync,
}

object ControlsFormat {
    /** U+2212, the minus sign of the mockups (wider than a hyphen, present in both embedded fonts). */
    const val MINUS: String = "\u2212"

    /** Which way [offsetMs] leans. */
    fun lean(offsetMs: Int): SyncLean = when {
        offsetMs > 0 -> SyncLean.SoundLater
        offsetMs < 0 -> SyncLean.PictureLater
        else -> SyncLean.InSync
    }

    /** The quick menu's A/V value without its unit: "+20", the minus sign then "20", or "0". */
    fun syncValue(offsetMs: Int): String = when {
        offsetMs > 0 -> "+$offsetMs"
        offsetMs < 0 -> "$MINUS${-offsetMs.toLong()}"
        else -> "0"
    }

    /** The nerd strip's A/V figure: like [syncValue], but "+0" for zero, as on the mockup. */
    fun syncShort(offsetMs: Int): String = if (offsetMs == 0) "+0" else syncValue(offsetMs)

    /** A frame rate with one decimal: "59.8". */
    fun fps(framesPerSecond: Double): String = oneDecimal(framesPerSecond.coerceAtLeast(0.0))

    /** A bit rate in Mb/s with one decimal, from kb/s: 12400 is "12.4". */
    fun megabits(kbps: Int): String = oneDecimal(kbps.coerceAtLeast(0) / 1000.0)

    /** A latency in ms with one decimal: "4.1". */
    fun millis(ms: Double): String = oneDecimal(ms.coerceAtLeast(0.0))

    /** A signed latency in ms with one decimal: "+0.8", the minus sign then "1.4", or "0.0". */
    fun signedMillis(ms: Double): String {
        val text = oneDecimal(kotlin.math.abs(ms))
        return when {
            text == oneDecimal(0.0) -> text
            ms > 0 -> "+$text"
            else -> "$MINUS$text"
        }
    }

    /** Whether [framesPerSecond] is healthy (the success colour) or low (the warning colour). */
    fun smooth(framesPerSecond: Double): Boolean = framesPerSecond >= Reducers.SMOOTH_FPS

    private fun oneDecimal(value: Double): String = String.format(Locale.ROOT, "%.1f", value)
}
