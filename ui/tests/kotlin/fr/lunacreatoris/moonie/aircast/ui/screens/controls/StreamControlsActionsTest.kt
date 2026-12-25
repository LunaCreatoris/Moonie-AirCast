package fr.lunacreatoris.moonie.aircast.ui.screens.controls

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.fake.FakeFixtures
import fr.lunacreatoris.moonie.aircast.core.fake.FakeEngine
import fr.lunacreatoris.moonie.aircast.core.fake.FakeScenario
import kotlinx.coroutines.test.TestScope
import kotlinx.coroutines.test.advanceUntilIdle
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Test

/** The quick menu's actions on the fake engine and an in-memory settings store. */
@OptIn(kotlinx.coroutines.ExperimentalCoroutinesApi::class)
class StreamControlsActionsTest {
    private fun TestScope.setup(initial: ReceiverSettings = ReceiverSettings()): Triple<FakeEngine, InMemorySettingsRepository, StreamControlsActions> {
        val engine = FakeEngine(FakeScenario.Mirroring)
        val settings = InMemorySettingsRepository(initial)
        return Triple(engine, settings, StreamControlsActions(engine, settings, this, ControlsSamples::config))
    }

    @Test
    fun `A V steps apply live and are stored`() = runTest {
        val (engine, settings, actions) = setup()
        actions.stepAvOffset(up = true)
        actions.stepAvOffset(up = true)
        actions.stepAvOffset(up = false)
        advanceUntilIdle()
        val sent = engine.calls.filterIsInstance<FakeEngine.Call.SetAvOffset>().map { it.offsetMs }
        assertEquals(listOf(10, 20, 10), sent)
        assertEquals(10, settings.settings.value.avOffsetMs)
    }

    @Test
    fun `A V steps clamp to the range at both ends`() = runTest {
        val (engine, settings, actions) = setup(ReceiverSettings(avOffsetMs = 500))
        actions.stepAvOffset(up = true)
        advanceUntilIdle()
        assertEquals(500, settings.settings.value.avOffsetMs)
        settings.update { it.copy(avOffsetMs = -500) }
        actions.stepAvOffset(up = false)
        advanceUntilIdle()
        assertEquals(-500, settings.settings.value.avOffsetMs)
        settings.update { it.copy(avOffsetMs = 9_999) }
        actions.stepAvOffset(up = false)
        advanceUntilIdle()
        assertEquals(490, settings.settings.value.avOffsetMs)
        val sent = engine.calls.filterIsInstance<FakeEngine.Call.SetAvOffset>().map { it.offsetMs }
        assertEquals(listOf(500, -500, 490), sent)
    }

    @Test
    fun `mute goes to the engine and is never stored`() = runTest {
        val initial = ReceiverSettings()
        val (engine, settings, actions) = setup(initial)
        actions.setMuted(true)
        actions.setMuted(false)
        advanceUntilIdle()
        assertEquals(
            listOf(FakeEngine.Call.SetMuted(true), FakeEngine.Call.SetMuted(false)),
            engine.calls.filterIsInstance<FakeEngine.Call.SetMuted>(),
        )
        assertEquals(initial, settings.settings.value)
    }

    @Test
    fun `nerd mode is the stored setting`() = runTest {
        val (engine, settings, actions) = setup()
        actions.toggleNerd()
        advanceUntilIdle()
        assertEquals(true, settings.settings.value.nerd)
        actions.toggleNerd()
        advanceUntilIdle()
        assertEquals(false, settings.settings.value.nerd)
        assertEquals(emptyList<FakeEngine.Call>(), engine.calls.filterIsInstance<FakeEngine.Call.SetMuted>())
    }

    @Test
    fun `disconnect ends the stream`() = runTest {
        val (engine, _, actions) = setup()
        actions.disconnect()
        assertEquals(listOf(FakeEngine.Call.Disconnect), engine.calls.filterIsInstance<FakeEngine.Call.Disconnect>())
    }

    @Test
    fun `restart stops then starts the engine on the stored settings and keeps paired devices and settings`() = runTest {
        val stored = ReceiverSettings(customName = "Den", access = AccessMode.OPEN, takeover = true, avOffsetMs = -30)
        val (engine, settings, actions) = setup(stored)
        val paired = engine.pairedDevices()
        actions.restart()
        advanceUntilIdle()
        val lifecycle = engine.calls.filter { it is FakeEngine.Call.Stop || it is FakeEngine.Call.Start }
        assertEquals(listOf(FakeEngine.Call.Stop, FakeEngine.Call.Start(ControlsSamples.config(stored))), lifecycle)
        assertEquals(stored, settings.settings.value)
        assertEquals(paired, engine.pairedDevices())
        assertEquals(ReceiverState.Idle("Den", FakeFixtures.ADDRESS), engine.state.value)
    }
}
