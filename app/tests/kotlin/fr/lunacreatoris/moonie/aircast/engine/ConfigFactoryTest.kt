package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.MaxFps
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.Resolution
import org.junit.Test
import kotlin.test.assertEquals

class ConfigFactoryTest {
    private val id = DeviceId("02:00:00:00:00:01")

    @Test
    fun `without a custom name the receiver announces the TV's own name`() {
        assertEquals("SHIELD", ConfigFactory.from(ReceiverSettings(), id, 0, 0, "SHIELD").name)
        assertEquals("Living room TV", ConfigFactory.from(ReceiverSettings(), id, 0, 0, "Living room TV").name)
    }

    @Test
    fun `a TV without a name announces the last-resort name`() {
        assertEquals(ReceiverSettings.DEFAULT_NAME, ConfigFactory.from(ReceiverSettings(), id, 0, 0, "").name)
    }

    @Test
    fun `a custom name wins over the TV's name`() {
        assertEquals("Den", ConfigFactory.from(ReceiverSettings(customName = "Den"), id, 0, 0, "SHIELD").name)
    }

    @Test
    fun `match screen takes the display size, landscape`() {
        val c = ConfigFactory.from(ReceiverSettings(), id, 2160, 3840, "SHIELD")
        assertEquals(3840 to 2160, c.maxWidth to c.maxHeight)
    }

    @Test
    fun `an unknown display falls back to 1080p`() {
        val c = ConfigFactory.from(ReceiverSettings(), id, 0, 0, "SHIELD")
        assertEquals(1920 to 1080, c.maxWidth to c.maxHeight)
    }

    @Test
    fun `a fixed resolution and every other setting pass through`() {
        val s =
            ReceiverSettings(
                customName = "Den",
                access = AccessMode.OPEN,
                pairing = PairingExpiry.Forever,
                takeover = true,
                resolution = Resolution.R1280x720,
                fps = MaxFps.Fps30,
                hevc = false,
                avOffsetMs = 900,
            )
        val c = ConfigFactory.from(s, id, 3840, 2160, "SHIELD")
        assertEquals("Den", c.name)
        assertEquals(id, c.deviceId)
        assertEquals(AccessMode.OPEN, c.access)
        assertEquals(PairingExpiry.Forever, c.pairing)
        assertEquals(true, c.takeover)
        assertEquals(1280 to 720, c.maxWidth to c.maxHeight)
        assertEquals(30, c.maxFps)
        assertEquals(false, c.hevc)
        assertEquals(500, c.avOffsetMs, "offset clamped to the allowed range")
    }
}
