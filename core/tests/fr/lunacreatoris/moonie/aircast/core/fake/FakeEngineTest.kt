package fr.lunacreatoris.moonie.aircast.core.fake

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.Capability
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.RejectReason
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.flow.toList
import kotlinx.coroutines.launch
import kotlinx.coroutines.test.UnconfinedTestDispatcher
import kotlinx.coroutines.test.runTest
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertIs
import kotlin.test.assertNotEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class FakeEngineTest {
    private fun config(name: String = "Den", offset: Int = 0, pairing: PairingExpiry = PairingExpiry.Days30) =
        ReceiverConfig(name, DeviceId("02:00:00:00:00:01"), AccessMode.PIN, pairing, false, 1920, 1080, 60, true, offset)

    @Test
    fun `every scenario starts in its state`() {
        val expected = mapOf(
            FakeScenario.Idle to ReceiverState.Idle::class,
            FakeScenario.Pin to ReceiverState.PinShown::class,
            FakeScenario.WrongPin to ReceiverState.PinShown::class,
            FakeScenario.Ask to ReceiverState.AskPending::class,
            FakeScenario.Mirroring to ReceiverState.Mirroring::class,
            FakeScenario.Nerd to ReceiverState.Mirroring::class,
            FakeScenario.AudioCover to ReceiverState.AudioOnly::class,
            FakeScenario.Lost to ReceiverState.ConnectionLost::class,
            FakeScenario.Error to ReceiverState.Error::class,
            FakeScenario.ManyDevices to ReceiverState.Idle::class,
            FakeScenario.EmptyDevices to ReceiverState.Idle::class,
            FakeScenario.AudioProgress to ReceiverState.AudioOnly::class,
            FakeScenario.AudioPaused to ReceiverState.AudioOnly::class,
        )
        assertEquals(FakeScenario.entries.toSet(), expected.keys)
        for ((scenario, type) in expected) {
            val engine = FakeEngine(scenario)
            assertEquals(type, engine.state.value::class, scenario.id)
            assertTrue(engine.running)
        }
    }

    @Test
    fun `scenario ids are unique and resolve back`() {
        for (s in FakeScenario.entries) assertEquals(s, FakeScenario.fromId(s.id))
        assertNull(FakeScenario.fromId("nope"))
        assertEquals(
            listOf(
                "idle", "pin", "wrong-pin", "ask", "mirroring", "nerd", "audio-cover", "lost", "error", "many-devices",
                "empty-devices", "audio-progress", "audio-paused",
            ),
            FakeScenario.entries.map { it.id },
        )
    }

    @Test
    fun `scenarios carry the fixture details`() = runTest {
        val pin = assertIs<ReceiverState.PinShown>(FakeEngine(FakeScenario.Pin).state.value)
        assertEquals(FakeFixtures.PIN, pin.pin)
        assertEquals(FakeFixtures.PIN_SECONDS_LEFT, pin.secondsLeft)
        assertEquals(0, pin.wrongTries)
        val wrong = assertIs<ReceiverState.PinShown>(FakeEngine(FakeScenario.WrongPin).state.value)
        assertEquals(1, wrong.wrongTries)
        assertEquals(4, wrong.pin.length)
        val audio = assertIs<ReceiverState.AudioOnly>(FakeEngine(FakeScenario.AudioCover).state.value)
        assertEquals(FakeFixtures.TRACK, audio.metadata)
        assertNotNull(audio.coverArt)
        assertNotNull(FakeEngine(FakeScenario.Nerd).stats.value)
        assertNull(FakeEngine(FakeScenario.Idle).stats.value)
        assertEquals(StopReason.WATCHDOG, assertIs<ReceiverState.ConnectionLost>(FakeEngine(FakeScenario.Lost).state.value).reason)
        assertEquals(FakeEngine.AC_ERR_NETWORK, assertIs<ReceiverState.Error>(FakeEngine(FakeScenario.Error).state.value).code)
        assertEquals(3, FakeEngine(FakeScenario.Idle).pairedDevices().size)
        assertEquals(0, FakeEngine(FakeScenario.EmptyDevices).pairedDevices().size)
        assertEquals(14, FakeEngine(FakeScenario.ManyDevices).pairedDevices().size)
    }

    @Test
    fun `audio scenarios carry their fixture details`() {
        val progress = assertIs<ReceiverState.AudioOnly>(FakeEngine(FakeScenario.AudioProgress).state.value)
        assertEquals(FakeFixtures.TRACK_PROGRESS, progress.progress)
        assertEquals(false, progress.paused)
        val paused = assertIs<ReceiverState.AudioOnly>(FakeEngine(FakeScenario.AudioPaused).state.value)
        assertEquals(FakeFixtures.TRACK_PROGRESS, paused.progress)
        assertEquals(true, paused.paused)
        assertNull(assertIs<ReceiverState.AudioOnly>(FakeEngine(FakeScenario.AudioCover).state.value).progress)
    }

    @Test
    fun `audio progress and pause move the audio state only`() {
        val engine = FakeEngine(FakeScenario.AudioCover)
        engine.simulateAudioProgress(10_000, 200_000)
        engine.simulateAudioPaused(true)
        val audio = assertIs<ReceiverState.AudioOnly>(engine.state.value)
        assertEquals(10_000, audio.progress?.positionMs)
        assertEquals(true, audio.paused)
        assertEquals(FakeFixtures.TRACK, audio.metadata)
        engine.simulateAudioPaused(false)
        assertEquals(false, assertIs<ReceiverState.AudioOnly>(engine.state.value).paused)
        val idle = FakeEngine(FakeScenario.Idle)
        idle.simulateAudioProgress(1, 2)
        idle.simulateAudioPaused(true)
        assertIs<ReceiverState.Idle>(idle.state.value)
    }

    @Test
    fun `same scenario, seed and clock give the same states`() = runTest {
        for (scenario in FakeScenario.entries) {
            val a = FakeEngine(scenario, ManualClock(), seed = 5)
            val b = FakeEngine(scenario, ManualClock(), seed = 5)
            assertEquals(a.state.value, b.state.value, scenario.id)
            assertEquals(a.stats.value, b.stats.value, scenario.id)
            assertEquals(a.pairedDevices(), b.pairedDevices(), scenario.id)
            assertEquals(a.diagnostics(), b.diagnostics(), scenario.id)
            repeat(3) {
                a.simulatePairing()
                b.simulatePairing()
                a.simulatePinEntry("nope")
                b.simulatePinEntry("nope")
                a.tick(61)
                b.tick(61)
            }
            assertEquals(a.state.value, b.state.value, scenario.id)
        }
    }

    @Test
    fun `different seeds draw different devices`() = runTest {
        val a = FakeEngine(FakeScenario.ManyDevices, seed = 1).pairedDevices()
        val b = FakeEngine(FakeScenario.ManyDevices, seed = 2).pairedDevices()
        assertNotEquals(a, b)
    }

    @Test
    fun `devices are dated from the injected clock`() = runTest {
        val clock = ManualClock(2_000_000_000_000L)
        val devices = FakeEngine(FakeScenario.Idle, clock).pairedDevices()
        assertEquals(2_000_000_000L, devices.first().pairedAtEpochS)
    }

    @Test
    fun `pin countdown ticks and renews from the seed`() {
        val engine = FakeEngine(FakeScenario.Pin)
        engine.tick(2)
        assertEquals(50, assertIs<ReceiverState.PinShown>(engine.state.value).secondsLeft)
        engine.tick(50)
        val renewed = assertIs<ReceiverState.PinShown>(engine.state.value)
        assertEquals(Reducers.PIN_LIFETIME_S, renewed.secondsLeft)
        assertEquals(4, renewed.pin.length)
        assertTrue(renewed.pin.all(Char::isDigit))
        FakeEngine(FakeScenario.Idle).also {
            it.tick(5)
            assertIs<ReceiverState.Idle>(it.state.value)
        }
    }

    @OptIn(ExperimentalCoroutinesApi::class)
    @Test
    fun `a wrong pin counts and a right pin pairs and mirrors`() = runTest {
        val clock = ManualClock()
        val engine = FakeEngine(FakeScenario.EmptyDevices, clock)
        val events = mutableListOf<EngineEvent>()
        val job = launch(UnconfinedTestDispatcher(testScheduler)) { engine.events.toList(events) }
        engine.start(config(pairing = PairingExpiry.Days7))
        engine.simulatePairing()
        val first = assertIs<ReceiverState.PinShown>(engine.state.value)
        engine.simulatePinEntry(if (first.pin == "0000") "1111" else "0000")
        val second = assertIs<ReceiverState.PinShown>(engine.state.value)
        assertEquals(1, second.wrongTries)
        engine.simulatePinEntry(second.pin)
        assertIs<ReceiverState.Mirroring>(engine.state.value)
        assertNotNull(engine.stats.value)
        val paired = engine.pairedDevices().single()
        assertEquals(FakeFixtures.MAC.deviceId, paired.id)
        assertEquals(clock.nowEpochS() + 7 * 86_400L, paired.expiresAtEpochS)
        assertTrue(events.any { it is EngineEvent.ClientRejected && it.reason == RejectReason.WRONG_PIN })
        assertTrue(events.any { it is EngineEvent.ClientPaired })
        assertTrue(events.contains(EngineEvent.VideoStarted))
        job.cancel()
    }

    @Test
    fun `ask admits or denies the matching request only`() {
        val engine = FakeEngine(FakeScenario.Ask)
        engine.decide(FakeFixtures.ASK_REQUEST_ID + 1, admit = true)
        assertIs<ReceiverState.AskPending>(engine.state.value)
        engine.decide(FakeFixtures.ASK_REQUEST_ID, admit = true)
        assertIs<ReceiverState.Mirroring>(engine.state.value)
        val denied = FakeEngine(FakeScenario.Ask)
        denied.decide(FakeFixtures.ASK_REQUEST_ID, admit = false)
        assertIs<ReceiverState.Idle>(denied.state.value)
        assertEquals(FakeEngine.Call.Decide(FakeFixtures.ASK_REQUEST_ID, false), denied.calls.single())
    }

    @Test
    fun `disconnect ends the stream and clears the stats`() {
        val engine = FakeEngine(FakeScenario.Nerd)
        engine.disconnect()
        assertIs<ReceiverState.Idle>(engine.state.value)
        assertNull(engine.stats.value)
    }

    @Test
    fun `connection lost, failure and back to idle`() {
        val engine = FakeEngine(FakeScenario.Mirroring)
        engine.simulateConnectionLost(StopReason.CONN_RESET)
        assertEquals(StopReason.CONN_RESET, assertIs<ReceiverState.ConnectionLost>(engine.state.value).reason)
        assertNull(engine.stats.value)
        engine.simulateBackToIdle()
        assertIs<ReceiverState.Idle>(engine.state.value)
        engine.simulateConnectionLost()
        assertIs<ReceiverState.Idle>(engine.state.value)
        engine.simulateFailure(-4)
        assertEquals(-4, assertIs<ReceiverState.Error>(engine.state.value).code)
    }

    @Test
    fun `mute and av offset are recorded, the offset clamped into the stats`() {
        val engine = FakeEngine(FakeScenario.Nerd)
        engine.setMuted(true)
        assertTrue(engine.muted)
        engine.setAvOffsetMs(9_000)
        assertEquals(500, engine.stats.value!!.audio!!.avOffsetMs)
        engine.setAvOffsetMs(-30)
        assertEquals(-30, engine.stats.value!!.audio!!.avOffsetMs)
        assertEquals(
            listOf(FakeEngine.Call.SetMuted(true), FakeEngine.Call.SetAvOffset(9_000), FakeEngine.Call.SetAvOffset(-30)),
            engine.calls,
        )
    }

    @Test
    fun `calls while stopped are recorded and ignored`() = runTest {
        val engine = FakeEngine(FakeScenario.Ask)
        engine.stop()
        assertEquals(false, engine.running)
        assertIs<ReceiverState.Idle>(engine.state.value)
        engine.setMuted(true)
        engine.simulateAccessRequest()
        engine.simulatePairing()
        assertEquals(false, engine.muted)
        assertIs<ReceiverState.Idle>(engine.state.value)
        engine.stop()
        engine.start(config("Attic"))
        assertTrue(engine.running)
        assertEquals(ReceiverState.Idle("Attic", FakeFixtures.ADDRESS), engine.state.value)
        assertEquals(FakeEngine.Call.Stop, engine.calls.first())
        assertEquals(false, FakeEngine(FakeScenario.Idle).apply { stop() }.diagnostics().mdnsRegistered)
    }

    @Test
    fun `apply renames an idle receiver and keeps the config`() {
        val engine = FakeEngine(FakeScenario.Idle)
        val c = config("Attic", offset = 40)
        engine.apply(c)
        assertEquals("Attic", assertIs<ReceiverState.Idle>(engine.state.value).name)
        assertEquals(c, engine.lastConfig)
    }

    @Test
    fun `remove and block change the device list`() = runTest {
        val engine = FakeEngine(FakeScenario.Idle)
        val first = engine.pairedDevices().first()
        engine.setBlocked(first.id, true)
        assertTrue(engine.pairedDevices().first().blocked)
        engine.removeDevice(first.id)
        assertEquals(2, engine.pairedDevices().size)
        engine.removeDevice(DeviceId("unknown"))
        engine.setBlocked(DeviceId("unknown"), true)
        assertEquals(2, engine.pairedDevices().size)
    }

    @Test
    fun `capabilities default to all and can be narrowed`() {
        assertEquals(Capability.entries.toSet(), FakeEngine().capabilities)
        val narrow = FakeEngine(capabilities = setOf(Capability.ASK))
        assertEquals(setOf(Capability.ASK), narrow.capabilities)
        assertEquals(setOf(Capability.ASK), narrow.diagnostics().capabilities)
    }

    @Test
    fun `cover art fixture is a stable png`() {
        val a = FakeFixtures.coverArtPng()
        assertContentEquals(a, FakeFixtures.coverArtPng())
        assertContentEquals(byteArrayOf(0x89.toByte(), 'P'.code.toByte(), 'N'.code.toByte(), 'G'.code.toByte()), a.copyOf(4))
        val iend = a.copyOfRange(a.size - 8, a.size - 4).toString(Charsets.US_ASCII)
        assertEquals("IEND", iend)
    }
}
