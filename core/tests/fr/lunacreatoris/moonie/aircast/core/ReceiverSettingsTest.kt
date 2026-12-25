package fr.lunacreatoris.moonie.aircast.core

import kotlin.test.Test
import kotlin.test.assertEquals

class ReceiverSettingsTest {
    @Test
    fun `defaults match the approved plan`() {
        val settings = ReceiverSettings()
        assertEquals(1, settings.schemaVersion)
        assertEquals(null, settings.customName)
        assertEquals(AccessMode.PIN, settings.access)
        assertEquals(PairingExpiry.Days30, settings.pairing)
        assertEquals(30, settings.pairing.days)
        assertEquals(false, settings.takeover)
        assertEquals(Resolution.MatchScreen, settings.resolution)
        assertEquals(MaxFps.Fps60, settings.fps)
        assertEquals(true, settings.hevc)
        assertEquals(0, settings.avOffsetMs)
        assertEquals(0, settings.screenBorderPermille)
        assertEquals(true, settings.coverArt)
        assertEquals(false, settings.nerd)
        assertEquals(true, settings.startOnBoot)
        assertEquals(true, settings.showOnConnect)
        // The update check is off, and the question not asked yet.
        assertEquals(false, settings.updateCheckAsked)
        assertEquals(false, settings.updateCheck)
        assertEquals(null, settings.updateLastCheckEpochMs)
    }

    @Test
    fun `the screen border goes from 0 to 10 percent in half-percent steps`() {
        assertEquals(0..100, ReceiverSettings.SCREEN_BORDER_RANGE_PERMILLE)
        assertEquals(5, ReceiverSettings.SCREEN_BORDER_STEP_PERMILLE)
    }

    @Test
    fun `choices offered match the plan`() {
        assertEquals(listOf(1, 7, 14, 30, 90, null), PairingExpiry.entries.map { it.days })
        assertEquals(
            listOf(null to null, 3840 to 2160, 1920 to 1080, 1280 to 720),
            Resolution.entries.map { it.width to it.height },
        )
        assertEquals(listOf(60, 30), MaxFps.entries.map { it.fps })
        assertEquals(-500..500, ReceiverSettings.AV_OFFSET_RANGE_MS)
        assertEquals(10, ReceiverSettings.AV_OFFSET_STEP_MS)
    }

    @Test
    fun `by default the receiver goes by the TV's own name`() {
        assertEquals("SHIELD", ReceiverSettings().nameOn("SHIELD"))
        assertEquals("Living room TV", ReceiverSettings().nameOn("  Living room TV "))
    }

    @Test
    fun `a TV without a name falls back to the last-resort name`() {
        assertEquals(ReceiverSettings.DEFAULT_NAME, ReceiverSettings().nameOn(""))
        assertEquals(ReceiverSettings.DEFAULT_NAME, ReceiverSettings().nameOn("   "))
    }

    @Test
    fun `a dirty TV name is announced and shown in its sanitised form`() {
        // The name the UI shows is the name the engine announces: control and bidi characters become spaces.
        assertEquals("Living room", ReceiverSettings().nameOn("Living\u0000room"))
        assertEquals("Den TV", ReceiverSettings().nameOn("\u202EDen\u0007TV\n"))
        assertEquals(ReceiverSettings.DEFAULT_NAME, ReceiverSettings().nameOn("\u0000\u200B"))
        // A TV name over the DNS label limit is cut to 63 UTF-8 bytes, never inside a character.
        assertEquals("a".repeat(ReceiverSettings.NAME_MAX_BYTES), ReceiverSettings().nameOn("a".repeat(80)))
        assertEquals("\u20ac".repeat(21), ReceiverSettings().nameOn("\u20ac".repeat(30)))
        val dirty = "Shield\u2028" + "x".repeat(70)
        assertEquals(ReceiverName.sanitize(dirty), ReceiverSettings().nameOn(dirty))
    }

    @Test
    fun `a custom name wins over the TV's name`() {
        assertEquals("Den", ReceiverSettings(customName = "Den").nameOn("SHIELD"))
        assertEquals("Den", ReceiverSettings(customName = "Den").nameOn(""))
    }
}
