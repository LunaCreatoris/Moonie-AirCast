package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.RejectReason
import fr.lunacreatoris.moonie.aircast.testing.FakeAdvertiser
import fr.lunacreatoris.moonie.aircast.testing.FakeEnvironment
import fr.lunacreatoris.moonie.aircast.testing.FakeNativeApi
import fr.lunacreatoris.moonie.aircast.testing.ManualEngineThread
import kotlinx.coroutines.test.runTest
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import kotlin.test.assertEquals
import kotlin.test.assertIs

/** The Ask timeout and the PIN brake as the real engine maps them, and the PIN cancel path. */
@RunWith(RobolectricTestRunner::class)
class RealEngineAskBrakeTest {
    private val native = FakeNativeApi()
    private val engine = RealEngine(native, "/data/files", FakeAdvertiser(), FakeEnvironment(), ManualEngineThread())
    private val config =
        ReceiverConfig(
            name = "Den",
            deviceId = DeviceId("02:11:22:33:44:55"),
            access = AccessMode.PIN,
            pairing = PairingExpiry.Days30,
            takeover = false,
            maxWidth = 1920,
            maxHeight = 1080,
            maxFps = 60,
            hevc = true,
            avOffsetMs = 0,
        )

    private fun send(
        type: EventType,
        session: Int = 3,
        i0: Int = 0,
        i1: Int = 0,
        s0: String = "",
        s1: String = "",
    ) = native.listener!!.onEvent(type.code, session, i0, i1, s0, s1)

    private fun started() = runTest { engine.start(config) }

    @Test
    fun `an ask request carries the engine's timeout, or the default when it gives none`() {
        started()
        send(EventType.ADMIT_REQUEST, i0 = 4, i1 = 12_000, s0 = "Pad", s1 = "11:22")
        assertEquals(12_000, assertIs<ReceiverState.AskPending>(engine.state.value).timeoutMs)
        send(EventType.ADMIT_REQUEST, i0 = 5, i1 = 0, s0 = "Pad", s1 = "11:22")
        assertEquals(ReceiverState.DEFAULT_ASK_TIMEOUT_MS, assertIs<ReceiverState.AskPending>(engine.state.value).timeoutMs)
    }

    @Test
    fun `the native brake shows the brake card`() {
        started()
        send(EventType.CLIENT_CONNECTED, s0 = "Mac", s1 = "Mac15,3")
        send(EventType.PIN_SHOWN, i0 = 1234, i1 = 2, s0 = "Mac")
        // The native order for the last wrong code: the code goes, then the refusal that says braked (i1 = 1).
        send(EventType.PIN_CLEARED)
        send(EventType.CLIENT_REJECTED, i0 = RejectReason.WRONG_PIN.code, i1 = BRAKED, s0 = "Mac")
        assertEquals(ReceiverState.PinBraked(ClientInfo("Mac", "Mac15,3", null), "192.0.2.20"), engine.state.value)
    }

    @Test
    fun `one wrong code is not the brake, and the next request shows a new code with the wrong-code note`() {
        started()
        send(EventType.CLIENT_CONNECTED, s0 = "Mac", s1 = "Mac15,3")
        send(EventType.PIN_SHOWN, i0 = 1234, s0 = "Mac")
        // The native order for a wrong code that does not brake: the code goes, then the refusal (i1 = 0).
        send(EventType.PIN_CLEARED)
        send(EventType.CLIENT_REJECTED, i0 = RejectReason.WRONG_PIN.code, i1 = 0, s0 = "Mac")
        assertIs<ReceiverState.Idle>(engine.state.value)
        send(EventType.PIN_SHOWN, i0 = 5678, i1 = 1, s0 = "Mac")
        val shown = assertIs<ReceiverState.PinShown>(engine.state.value)
        assertEquals("5678", shown.pin)
        assertEquals(1, shown.wrongTries)
    }

    @Test
    fun `a wrong code while a PIN shows is not the brake`() {
        started()
        send(EventType.PIN_SHOWN, i0 = 1234, s0 = "Mac")
        send(EventType.CLIENT_REJECTED, i0 = RejectReason.WRONG_PIN.code, s0 = "Mac")
        assertIs<ReceiverState.PinShown>(engine.state.value)
    }

    @Test
    fun `other refusals never brake`() {
        started()
        send(EventType.CLIENT_REJECTED, i0 = RejectReason.BLOCKED.code, s0 = "Mac")
        assertIs<ReceiverState.Idle>(engine.state.value)
    }

    @Test
    fun `the brake ends with a new code, a closed connection or a cancel`() {
        started()
        send(EventType.CLIENT_CONNECTED, s0 = "Mac")
        send(EventType.CLIENT_REJECTED, i0 = RejectReason.WRONG_PIN.code, i1 = BRAKED, s0 = "Mac")
        assertIs<ReceiverState.PinBraked>(engine.state.value)
        send(EventType.PIN_SHOWN, i0 = 42, s0 = "Mac")
        assertIs<ReceiverState.PinShown>(engine.state.value)

        send(EventType.PIN_CLEARED)
        send(EventType.CLIENT_REJECTED, i0 = RejectReason.WRONG_PIN.code, i1 = BRAKED, s0 = "Mac")
        assertIs<ReceiverState.PinBraked>(engine.state.value)
        send(EventType.CONN_CLOSED)
        assertIs<ReceiverState.Idle>(engine.state.value)

        send(EventType.CLIENT_CONNECTED, session = 7, s0 = "Mac")
        send(EventType.CLIENT_REJECTED, session = 7, i0 = RejectReason.WRONG_PIN.code, i1 = BRAKED, s0 = "Mac")
        engine.disconnect()
        assertIs<ReceiverState.Idle>(engine.state.value)
        assertEquals("disconnect(7)", native.calls.last())
    }

    @Test
    fun `cancelling a PIN drops the client and leaves the code at once`() {
        started()
        send(EventType.CLIENT_CONNECTED, session = 5, s0 = "Mac")
        send(EventType.PIN_SHOWN, session = 5, i0 = 42, s0 = "Mac")
        engine.disconnect()
        assertIs<ReceiverState.Idle>(engine.state.value)
        assertEquals("disconnect(5)", native.calls.last())
    }

    @Test
    fun `applying the configuration the engine already runs changes nothing`() {
        started()
        engine.apply(config.copy(name = "Kitchen"))
        engine.apply(config.copy(name = "Kitchen"))
        assertEquals(1, native.calls.count { it.startsWith("reconfigure") })
    }

    private companion object {
        /** CLIENT_REJECTED.i1 for WRONG_PIN when pairing is braked (events.h). */
        const val BRAKED = 1
    }
}
