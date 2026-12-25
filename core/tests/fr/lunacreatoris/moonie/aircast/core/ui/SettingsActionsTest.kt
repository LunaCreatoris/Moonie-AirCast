package fr.lunacreatoris.moonie.aircast.core.ui

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.MaxFps
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.Resolution
import kotlin.test.Test
import kotlin.test.assertEquals

class SettingsActionsTest {
    private val defaults = ReceiverSettings()

    @Test
    fun `toggles flip their own field only`() {
        assertEquals(defaults.copy(startOnBoot = false), SettingsActions.toggle(defaults, SettingId.StartOnBoot))
        assertEquals(defaults.copy(showOnConnect = false), SettingsActions.toggle(defaults, SettingId.ShowOnConnect))
        assertEquals(defaults.copy(takeover = true), SettingsActions.toggle(defaults, SettingId.Takeover))
        assertEquals(defaults.copy(hevc = false), SettingsActions.toggle(defaults, SettingId.Hevc))
        assertEquals(defaults.copy(coverArt = false), SettingsActions.toggle(defaults, SettingId.CoverArt))
        assertEquals(defaults.copy(nerd = true), SettingsActions.toggle(defaults, SettingId.Nerd))
        assertEquals(defaults, SettingsActions.toggle(SettingsActions.toggle(defaults, SettingId.Nerd), SettingId.Nerd))
    }

    @Test
    fun `the update switch answers the question and flips the check only`() {
        val on = SettingsActions.toggle(defaults, SettingId.UpdateCheck)
        assertEquals(defaults.copy(updateCheckAsked = true, updateCheck = true), on)
        assertEquals(defaults.copy(updateCheckAsked = true, updateCheck = false), SettingsActions.toggle(on, SettingId.UpdateCheck))
    }

    @Test
    fun `answering the update question stores the answer, never the time`() {
        val stamped = defaults.copy(updateLastCheckEpochMs = 42L, nerd = true)
        assertEquals(stamped.copy(updateCheckAsked = true, updateCheck = true), SettingsActions.answerUpdate(stamped, true))
        assertEquals(stamped.copy(updateCheckAsked = true, updateCheck = false), SettingsActions.answerUpdate(stamped, false))
    }

    @Test
    fun `stamping a check writes its time only`() {
        assertEquals(defaults.copy(updateLastCheckEpochMs = 7L), SettingsActions.stampUpdateCheck(defaults, 7L))
        val answered = defaults.copy(updateCheckAsked = true, updateCheck = true, updateLastCheckEpochMs = 1L)
        assertEquals(answered.copy(updateLastCheckEpochMs = 9L), SettingsActions.stampUpdateCheck(answered, 9L))
    }

    @Test
    fun `rows that are not toggles or cycles leave the settings alone`() {
        val others = SettingId.entries - setOf(
            SettingId.StartOnBoot, SettingId.ShowOnConnect, SettingId.Takeover, SettingId.Hevc, SettingId.CoverArt,
            SettingId.Nerd, SettingId.UpdateCheck,
        )
        for (id in others) assertEquals(defaults, SettingsActions.toggle(defaults, id), "toggle $id")
        val notCycles = SettingId.entries - setOf(SettingId.Access, SettingId.Pairing, SettingId.Resolution, SettingId.Fps)
        for (id in notCycles) assertEquals(defaults, SettingsActions.cycle(defaults, id), "cycle $id")
    }

    @Test
    fun `cycles go forward and back and wrap around`() {
        assertEquals(AccessMode.ASK, SettingsActions.cycle(defaults, SettingId.Access).access)
        assertEquals(AccessMode.OPEN, SettingsActions.cycle(defaults, SettingId.Access, forward = false).access)
        assertEquals(PairingExpiry.Days90, SettingsActions.cycle(defaults, SettingId.Pairing).pairing)
        val forever = defaults.copy(pairing = PairingExpiry.Forever)
        assertEquals(PairingExpiry.Days1, SettingsActions.cycle(forever, SettingId.Pairing).pairing)
        assertEquals(Resolution.R3840x2160, SettingsActions.cycle(defaults, SettingId.Resolution).resolution)
        assertEquals(Resolution.R1280x720, SettingsActions.cycle(defaults, SettingId.Resolution, forward = false).resolution)
        assertEquals(MaxFps.Fps30, SettingsActions.cycle(defaults, SettingId.Fps).fps)
        assertEquals(MaxFps.Fps30, SettingsActions.cycle(defaults, SettingId.Fps, forward = false).fps)
        var s = defaults
        repeat(PairingExpiry.entries.size) { s = SettingsActions.cycle(s, SettingId.Pairing) }
        assertEquals(defaults, s)
    }

    @Test
    fun `the av offset steps by ten and stops at both ends`() {
        assertEquals(10, SettingsActions.stepAvOffset(defaults, up = true).avOffsetMs)
        assertEquals(-10, SettingsActions.stepAvOffset(defaults, up = false).avOffsetMs)
        assertEquals(500, SettingsActions.nextAvOffset(500, up = true))
        assertEquals(500, SettingsActions.nextAvOffset(490, up = true))
        assertEquals(-500, SettingsActions.nextAvOffset(-500, up = false))
        assertEquals(500, SettingsActions.nextAvOffset(10_000, up = true))
        assertEquals(490, SettingsActions.nextAvOffset(10_000, up = false))
    }

    @Test
    fun `the screen border steps by half a percent and stops at both ends`() {
        assertEquals(5, SettingsActions.step(defaults, SettingId.ScreenBorder, up = true).screenBorderPermille)
        assertEquals(0, SettingsActions.step(defaults, SettingId.ScreenBorder, up = false).screenBorderPermille)
        assertEquals(100, SettingsActions.nextScreenBorder(100, up = true))
        assertEquals(100, SettingsActions.nextScreenBorder(95, up = true))
        assertEquals(95, SettingsActions.nextScreenBorder(100, up = false))
        assertEquals(0, SettingsActions.nextScreenBorder(5, up = false))
        // A value out of range or off the step is brought back onto the scale before it moves.
        assertEquals(100, SettingsActions.nextScreenBorder(10_000, up = true))
        assertEquals(95, SettingsActions.nextScreenBorder(10_000, up = false))
        assertEquals(5, SettingsActions.nextScreenBorder(-40, up = true))
        assertEquals(40, SettingsActions.nextScreenBorder(33, up = true))
        assertEquals(30, SettingsActions.nextScreenBorder(37, up = false))
    }

    @Test
    fun `step moves the row it is given only`() {
        assertEquals(defaults.copy(avOffsetMs = 10), SettingsActions.step(defaults, SettingId.AvSync, up = true))
        assertEquals(defaults.copy(screenBorderPermille = 5), SettingsActions.step(defaults, SettingId.ScreenBorder, up = true))
        for (id in SettingId.entries - setOf(SettingId.AvSync, SettingId.ScreenBorder)) {
            assertEquals(defaults, SettingsActions.step(defaults, id, up = true), "step $id")
        }
    }

    @Test
    fun `using the TV's name drops the custom name`() {
        val renamed = SettingsActions.rename(defaults, "Den")
        assertEquals("Den", renamed.nameOn("SHIELD"))
        val back = SettingsActions.useTvName(renamed)
        assertEquals(null, back.customName)
        assertEquals("SHIELD", back.nameOn("SHIELD"))
        assertEquals(renamed.copy(customName = null), back)
    }

    @Test
    fun `rename trims a valid name and refuses an invalid one`() {
        assertEquals("Den", SettingsActions.rename(defaults, "  Den ").customName)
        assertEquals(defaults, SettingsActions.rename(defaults, "   "))
        assertEquals(defaults, SettingsActions.rename(defaults, "x".repeat(41)))
    }
}
