package fr.lunacreatoris.moonie.aircast.core.ui

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.MaxFps
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverName
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.Resolution

/**
 * What a settings row does when pressed, as pure transforms of [ReceiverSettings]: a screen passes them to
 * SettingsRepository.update. Rows a transform does not handle leave the settings unchanged.
 */
object SettingsActions {
    /** Flips a toggle row. */
    fun toggle(settings: ReceiverSettings, id: SettingId): ReceiverSettings = when (id) {
        SettingId.StartOnBoot -> settings.copy(startOnBoot = !settings.startOnBoot)
        SettingId.ShowOnConnect -> settings.copy(showOnConnect = !settings.showOnConnect)
        SettingId.Takeover -> settings.copy(takeover = !settings.takeover)
        SettingId.Hevc -> settings.copy(hevc = !settings.hevc)
        SettingId.CoverArt -> settings.copy(coverArt = !settings.coverArt)
        SettingId.Nerd -> settings.copy(nerd = !settings.nerd)
        SettingId.UpdateCheck -> answerUpdate(settings, !settings.updateCheck)
        else -> settings
    }

    /** The user's answer to the update check question, or the switch moved: either way the question is answered. */
    fun answerUpdate(settings: ReceiverSettings, enabled: Boolean): ReceiverSettings =
        settings.copy(updateCheckAsked = true, updateCheck = enabled)

    /**
     * Records that an update check started at [nowMs]. Only the time changes, so a stamp written after a reset
     * never brings the consent back.
     */
    fun stampUpdateCheck(settings: ReceiverSettings, nowMs: Long): ReceiverSettings =
        settings.copy(updateLastCheckEpochMs = nowMs)

    /** Moves a cycle row to its next option ([forward]) or its previous one, wrapping around at both ends. */
    fun cycle(settings: ReceiverSettings, id: SettingId, forward: Boolean = true): ReceiverSettings = when (id) {
        SettingId.Access -> settings.copy(access = step(AccessMode.entries, settings.access, forward))
        SettingId.Pairing -> settings.copy(pairing = step(PairingExpiry.entries, settings.pairing, forward))
        SettingId.Resolution -> settings.copy(resolution = step(Resolution.entries, settings.resolution, forward))
        SettingId.Fps -> settings.copy(fps = step(MaxFps.entries, settings.fps, forward))
        else -> settings
    }

    /** Moves the stepper row [id] (A/V sync, screen border) one step up ([up]) or down, clamped to its range. */
    fun step(settings: ReceiverSettings, id: SettingId, up: Boolean): ReceiverSettings = when (id) {
        SettingId.AvSync -> stepAvOffset(settings, up)
        SettingId.ScreenBorder -> settings.copy(screenBorderPermille = nextScreenBorder(settings.screenBorderPermille, up))
        else -> settings
    }

    /**
     * The screen border one step from [current], clamped to [ReceiverSettings.SCREEN_BORDER_RANGE_PERMILLE]. A
     * value off the step is first rounded to the nearest step, so the control always lands on its scale.
     */
    fun nextScreenBorder(current: Int, up: Boolean): Int {
        val range = ReceiverSettings.SCREEN_BORDER_RANGE_PERMILLE
        val step = ReceiverSettings.SCREEN_BORDER_STEP_PERMILLE
        val snapped = (current.coerceIn(range) + step / 2) / step * step
        return (snapped + if (up) step else -step).coerceIn(range)
    }

    /** Moves the A/V stepper by one step up ([up]) or down, clamped to the allowed range. */
    fun stepAvOffset(settings: ReceiverSettings, up: Boolean): ReceiverSettings =
        settings.copy(avOffsetMs = nextAvOffset(settings.avOffsetMs, up))

    /** The A/V offset one step from [current], clamped to [ReceiverSettings.AV_OFFSET_RANGE_MS]. */
    fun nextAvOffset(current: Int, up: Boolean): Int {
        val delta = if (up) ReceiverSettings.AV_OFFSET_STEP_MS else -ReceiverSettings.AV_OFFSET_STEP_MS
        return (current.coerceIn(ReceiverSettings.AV_OFFSET_RANGE_MS) + delta)
            .coerceIn(ReceiverSettings.AV_OFFSET_RANGE_MS)
    }

    /** Renames the receiver, trimmed, for good; a name [ReceiverName.problem] refuses leaves the settings unchanged. */
    fun rename(settings: ReceiverSettings, name: String): ReceiverSettings =
        if (ReceiverName.problem(name) == null) settings.copy(customName = name.trim()) else settings

    /** Drops the custom name: the receiver follows the TV's own name again, renames included. */
    fun useTvName(settings: ReceiverSettings): ReceiverSettings = settings.copy(customName = null)

    private fun <T> step(options: List<T>, current: T, forward: Boolean): T {
        val index = options.indexOf(current).coerceAtLeast(0)
        val next = if (forward) index + 1 else index - 1 + options.size
        return options[next % options.size]
    }
}
