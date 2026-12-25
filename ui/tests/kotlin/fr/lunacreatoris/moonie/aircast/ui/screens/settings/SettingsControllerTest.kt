package fr.lunacreatoris.moonie.aircast.ui.screens.settings

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.MaxFps
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.Resolution
import fr.lunacreatoris.moonie.aircast.core.fake.FakeEngine
import fr.lunacreatoris.moonie.aircast.core.ui.SettingId
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class SettingsControllerTest {
    private val repository = InMemorySettingsRepository(SettingsFixtures.defaults)
    private val engine = FakeEngine()
    private val controller = SettingsController(repository, engine, SettingsFixtures::toConfig)

    private val stored: ReceiverSettings get() = repository.settings.value

    private fun applied(): List<FakeEngine.Call.Apply> = engine.calls.filterIsInstance<FakeEngine.Call.Apply>()

    @Test
    fun `every toggle is stored and applied`() = runTest {
        val flips = mapOf<SettingId, (ReceiverSettings) -> Boolean>(
            SettingId.StartOnBoot to { it.startOnBoot },
            SettingId.ShowOnConnect to { it.showOnConnect },
            SettingId.Takeover to { it.takeover },
            SettingId.Hevc to { it.hevc },
            SettingId.CoverArt to { it.coverArt },
            SettingId.Nerd to { it.nerd },
        )
        for ((id, read) in flips) {
            val before = read(stored)
            controller.toggle(id)
            assertEquals("$id", !before, read(stored))
            assertEquals("$id applied", SettingsFixtures.toConfig(stored), applied().last().config)
        }
        assertEquals(flips.size, applied().size)
        assertTrue(engine.lastConfig!!.takeover)
        assertFalse(engine.lastConfig!!.hevc)
    }

    @Test
    fun `every cycle is stored and applied, both ways`() = runTest {
        controller.cycle(SettingId.Access, forward = true)
        assertEquals(AccessMode.ASK, stored.access)
        assertEquals(AccessMode.ASK, engine.lastConfig!!.access)
        controller.cycle(SettingId.Access, forward = false)
        controller.cycle(SettingId.Access, forward = false)
        assertEquals(AccessMode.OPEN, stored.access)

        controller.cycle(SettingId.Pairing, forward = true)
        controller.cycle(SettingId.Pairing, forward = true)
        assertEquals(PairingExpiry.Forever, stored.pairing)
        assertEquals(PairingExpiry.Forever, engine.lastConfig!!.pairing)

        controller.cycle(SettingId.Resolution, forward = true)
        controller.cycle(SettingId.Resolution, forward = true)
        assertEquals(Resolution.R1920x1080, stored.resolution)
        assertEquals(1920, engine.lastConfig!!.maxWidth)

        controller.cycle(SettingId.Fps, forward = true)
        assertEquals(MaxFps.Fps30, stored.fps)
        assertEquals(30, engine.lastConfig!!.maxFps)
        assertEquals(8, applied().size)
    }

    @Test
    fun `the A-V offset steps by 10 ms and stops at the range ends`() = runTest {
        controller.stepAvOffset(up = false)
        assertEquals(-10, stored.avOffsetMs)
        assertEquals(-10, engine.lastConfig!!.avOffsetMs)
        repeat(60) { controller.stepAvOffset(up = true) }
        assertEquals(500, stored.avOffsetMs)
    }

    @Test
    fun `the screen border steps by half a percent, stops at 10 percent and leaves the engine's config alone`() = runTest {
        controller.step(SettingId.ScreenBorder, up = false)
        assertEquals(0, stored.screenBorderPermille)
        controller.step(SettingId.ScreenBorder, up = true)
        assertEquals(5, stored.screenBorderPermille)
        assertEquals(SettingsFixtures.toConfig(SettingsFixtures.defaults), engine.lastConfig)
        repeat(30) { controller.step(SettingId.ScreenBorder, up = true) }
        assertEquals(100, stored.screenBorderPermille)
    }

    @Test
    fun `step moves the A-V offset too`() = runTest {
        controller.step(SettingId.AvSync, up = true)
        assertEquals(10, stored.avOffsetMs)
        assertEquals(10, engine.lastConfig!!.avOffsetMs)
    }

    @Test
    fun `a valid name is stored trimmed and applied, an invalid one changes nothing`() = runTest {
        assertTrue(controller.rename("  Den TV "))
        assertEquals("Den TV", stored.customName)
        assertEquals("Den TV", engine.lastConfig!!.name)
        val calls = engine.calls.size
        assertFalse(controller.rename("   "))
        assertFalse(controller.rename("x".repeat(41)))
        assertFalse(controller.rename("\u00e9".repeat(32))) // 32 characters, but 64 UTF-8 bytes
        assertEquals("Den TV", stored.customName)
        assertEquals(calls, engine.calls.size)
    }

    @Test
    fun `using the TV's name drops the custom name and applies the TV's name`() = runTest {
        controller.rename("Den")
        controller.useTvName()
        assertEquals(null, stored.customName)
        assertEquals(SettingsFixtures.TV_NAME, engine.lastConfig!!.name)
    }

    @Test
    fun `remove and block go to the engine`() = runTest {
        controller.setBlocked(DeviceId("mac-0001"), true)
        controller.removeDevice(DeviceId("phone-0001"))
        assertEquals(
            listOf(
                FakeEngine.Call.SetBlocked(DeviceId("mac-0001"), true),
                FakeEngine.Call.RemoveDevice(DeviceId("phone-0001")),
            ),
            engine.calls,
        )
        assertEquals(listOf("mac-0001" to true, "tablet-0001" to true), controller.pairedDevices().map { it.id.value to it.blocked })
    }

    @Test
    fun `reset forgets every device, restores the defaults and applies them`() = runTest {
        controller.toggle(SettingId.Nerd)
        controller.rename("Den")
        controller.step(SettingId.ScreenBorder, up = true)
        controller.reset()
        assertEquals(ReceiverSettings(), stored)
        assertEquals(emptyList<Any>(), controller.pairedDevices())
        assertEquals(3, engine.calls.filterIsInstance<FakeEngine.Call.RemoveDevice>().size)
        assertEquals(SettingsFixtures.toConfig(ReceiverSettings()), engine.lastConfig)
    }
}
