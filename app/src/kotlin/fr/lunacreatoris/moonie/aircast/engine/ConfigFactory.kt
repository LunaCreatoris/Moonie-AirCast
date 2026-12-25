package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverName
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.Resolution

/** Resolves the stored settings for this device into what the engine runs with. */
object ConfigFactory {
    /** The size offered when the display's own size is unknown. */
    const val FALLBACK_WIDTH = 1920
    const val FALLBACK_HEIGHT = 1080

    /**
     * [displayWidth] and [displayHeight] are the display's size in pixels (either orientation, 0 when unknown);
     * they replace [Resolution.MatchScreen]. The size is always given landscape. [tvName] is the TV's own name,
     * which the receiver announces unless the user typed a name of its own. The TV's name is made announceable
     * by [ReceiverName.sanitize]: no NUL or control character, one DNS label at most, never empty.
     */
    fun from(
        settings: ReceiverSettings,
        deviceId: DeviceId,
        displayWidth: Int,
        displayHeight: Int,
        tvName: String,
    ): ReceiverConfig {
        val (w, h) =
            when (val r = settings.resolution) {
                Resolution.MatchScreen -> {
                    if (displayWidth > 0 && displayHeight > 0) {
                        maxOf(displayWidth, displayHeight) to minOf(displayWidth, displayHeight)
                    } else {
                        FALLBACK_WIDTH to FALLBACK_HEIGHT
                    }
                }

                else -> {
                    requireNotNull(r.width) to requireNotNull(r.height)
                }
            }
        return ReceiverConfig(
            name = ReceiverName.sanitize(settings.nameOn(tvName)),
            deviceId = deviceId,
            access = settings.access,
            pairing = settings.pairing,
            takeover = settings.takeover,
            maxWidth = w,
            maxHeight = h,
            maxFps = settings.fps.fps,
            hevc = settings.hevc,
            avOffsetMs = settings.avOffsetMs.coerceIn(ReceiverSettings.AV_OFFSET_RANGE_MS),
        )
    }
}
