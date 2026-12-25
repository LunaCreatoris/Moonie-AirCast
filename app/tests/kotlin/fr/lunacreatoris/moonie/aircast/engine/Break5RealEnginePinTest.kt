package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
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

/**
 * Breaker round 5: the newcomer's PIN that round 4 keeps on screen once the streaming client's last connection
 * closes.
 */
@RunWith(RobolectricTestRunner::class)
class Break5RealEnginePinTest {
    private val native = FakeNativeApi()
    private val thread = ManualEngineThread()
    private val engine = RealEngine(native, "/data/files", FakeAdvertiser(), FakeEnvironment(), thread)

    private val config =
        ReceiverConfig(
            name = "Den",
            deviceId = DeviceId("02:11:22:33:44:55"),
            access = AccessMode.PIN,
            pairing = PairingExpiry.Days30,
            takeover = true,
            maxWidth = 1920,
            maxHeight = 1080,
            maxFps = 60,
            hevc = true,
            avOffsetMs = 0,
        )

    private fun send(
        type: EventType,
        session: Int,
        i0: Int = 0,
        i1: Int = 0,
        s0: String = "",
        s1: String = "",
    ) = native.listener!!.onEvent(type.code, session, i0, i1, s0, s1)

    private fun mirror(session: Int) =
        send(EventType.VIDEO_CONFIGURED, session, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)

    // Hole (medium): the kept code is dropped by the next stream of an already paired client. The native engine
    // tags a newcomer's PIN_SHOWN with the streaming session (the newcomer has none yet) and keeps the code until
    // it is used (ac_pin_paired emits PIN_CLEARED), expires (PIN_CLEARED) or is asked for again. Here the paired
    // phone that was mirroring comes back on a new session and mirrors again without any code: no PIN_CLEARED is
    // sent, the code is still valid in the native engine, yet endPinFor() takes the stream for "the code was
    // right" (the old streaming session was reset by CONN_CLOSED, so any session passes) and removes the PIN from
    // the screen. The Mac that asked for it can no longer read the code it must type. A right code always comes
    // with PIN_CLEARED, so a stream alone never needs to end a PIN.
    @Test
    fun `a paired client streaming again keeps a newcomer's code that was never used`() {
        runTest { engine.start(config) }
        send(EventType.CLIENT_CONNECTED, 2, s0 = "Phone", s1 = "iPhone15,2")
        mirror(2)
        send(EventType.PIN_SHOWN, 2, i0 = 1234, s0 = "Mac")
        send(EventType.VIDEO_STOPPED, 2, i0 = StopReason.CONN_DESTROY.code)
        send(EventType.CONN_CLOSED, 2)
        assertEquals("1234", assertIs<ReceiverState.PinShown>(engine.state.value, "round 4: the code stays").pin)

        // The paired phone reconnects and mirrors again: no code involved, no PIN_CLEARED from the native engine.
        send(EventType.CLIENT_CONNECTED, 3, s0 = "Phone", s1 = "iPhone15,2")
        mirror(3)
        val shown = assertIs<ReceiverState.PinShown>(engine.state.value, "the Mac's code is still valid, it must stay up")
        assertEquals("1234", shown.pin)

        // Only the native engine's PIN_CLEARED ends it; the phone's mirror is then the screen.
        send(EventType.PIN_CLEARED, 3)
        assertEquals("Phone", assertIs<ReceiverState.Mirroring>(engine.state.value).client.name)
    }
}
