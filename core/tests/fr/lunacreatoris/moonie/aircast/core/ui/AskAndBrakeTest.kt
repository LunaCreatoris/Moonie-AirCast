package fr.lunacreatoris.moonie.aircast.core.ui

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.fake.FakeEngine
import fr.lunacreatoris.moonie.aircast.core.fake.FakeFixtures
import fr.lunacreatoris.moonie.aircast.core.fake.FakeScenario
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertIs
import kotlin.test.assertNull

/** The Ask timeout carried by the engine state, and the PIN brake as a state of its own. */
class AskAndBrakeTest {
    private val app = AppInfo("0.1.0", "arm64-v8a")
    private val client = ClientInfo("MacBook Pro", "Mac15,3", DeviceId("aa:bb"))
    private val settings = ReceiverSettings(customName = "Den", access = AccessMode.ASK)

    private fun askOf(state: ReceiverState): AskUiState =
        assertIs<StreamUiState.Ask>(Reducers.stream(state, settings, app)).ask

    @Test
    fun `an ask request waits the native default unless told otherwise`() {
        assertEquals(30_000, ReceiverState.AskPending(1, client).timeoutMs)
        assertEquals(ReceiverState.DEFAULT_ASK_TIMEOUT_MS, StreamReducers.ASK_TIMEOUT_S * 1000)
    }

    @Test
    fun `the ask overlay counts down the engine's own timeout, rounded up to whole seconds`() {
        assertEquals(12, askOf(ReceiverState.AskPending(1, client, timeoutMs = 12_000)).timeoutS)
        assertEquals(13, askOf(ReceiverState.AskPending(1, client, timeoutMs = 12_001)).timeoutS)
        assertEquals(1, askOf(ReceiverState.AskPending(1, client, timeoutMs = 1)).timeoutS)
    }

    @Test
    fun `a missing or broken timeout falls back to the default`() {
        assertEquals(StreamReducers.ASK_TIMEOUT_S, askOf(ReceiverState.AskPending(1, client, timeoutMs = 0)).timeoutS)
        assertEquals(StreamReducers.ASK_TIMEOUT_S, askOf(ReceiverState.AskPending(1, client, timeoutMs = -5)).timeoutS)
    }

    @Test
    fun `the ask countdown runs for the given number of seconds`() {
        val clock = ManualClock()
        val countdown = StreamReducers.askCountdown(clock.nowMonotonicMs(), totalS = 12)
        assertEquals(12, countdown.secondsLeft(clock.nowMonotonicMs()))
        clock.advanceSeconds(12)
        assertEquals(0, countdown.secondsLeft(clock.nowMonotonicMs()))
        assertEquals(StreamReducers.ASK_TIMEOUT_S, StreamReducers.askCountdown(0L).totalS)
    }

    @Test
    fun `a braked pairing keeps home underneath, with the receiver's address`() {
        val state = ReceiverState.PinBraked(client, "192.0.2.2")
        val home = assertIs<StreamUiState.Home>(Reducers.stream(state, settings, app)).home
        assertEquals("Den", home.name)
        assertEquals("192.0.2.2", home.address)
        assertEquals(HomeStatus.Ready, home.status)
    }

    @Test
    fun `the braked overlay shows for the braked state only`() {
        assertEquals(
            PinBrakedUiState("Den"),
            StreamReducers.pinBraked(ReceiverState.PinBraked(client, null), settings),
        )
        assertNull(StreamReducers.pinBraked(ReceiverState.Idle("Den", null), settings))
        assertNull(StreamReducers.pinBraked(ReceiverState.PinShown("1234", client, 60, 2), settings))
    }

    @Test
    fun `the fake engine brakes pairing and carries an ask timeout`() {
        val engine = FakeEngine(FakeScenario.Idle)
        engine.simulatePinBraked()
        assertEquals(ReceiverState.PinBraked(FakeFixtures.MAC, FakeFixtures.ADDRESS), engine.state.value)
        engine.disconnect()
        assertIs<ReceiverState.Idle>(engine.state.value)
        engine.simulateAccessRequest(timeoutMs = 12_000)
        assertEquals(12_000, assertIs<ReceiverState.AskPending>(engine.state.value).timeoutMs)
    }
}
