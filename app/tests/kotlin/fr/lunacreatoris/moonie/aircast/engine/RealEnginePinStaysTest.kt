package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.RejectReason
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
 * A code on screen ends only with the native engine's PIN_CLEARED (the code used, expired, or the access mode
 * changed) or the user's Cancel, never with a stream; and [RealEngine.under] gives the screen under the prompt.
 */
@RunWith(RobolectricTestRunner::class)
class RealEnginePinStaysTest {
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

    @Test
    fun `the streaming client restarting its mirror on the same session keeps a newcomer's code`() {
        runTest { engine.start(config) }
        send(EventType.CLIENT_CONNECTED, 2, s0 = "Phone", s1 = "iPhone15,2")
        mirror(2)
        send(EventType.PIN_SHOWN, 2, i0 = 1234, s0 = "Mac")
        // The phone stops its mirror and starts it again on the same connection: no code involved.
        send(EventType.VIDEO_STOPPED, 2, i0 = StopReason.MIRROR_STOPPED.code)
        assertIs<ReceiverState.Idle>(engine.under.value, "no stream under the code any more")
        mirror(2)
        assertEquals("1234", assertIs<ReceiverState.PinShown>(engine.state.value, "the Mac's code stays up").pin)
        assertEquals("Phone", assertIs<ReceiverState.Mirroring>(engine.under.value).client.name)

        send(EventType.PIN_CLEARED, 2)
        assertEquals("Phone", assertIs<ReceiverState.Mirroring>(engine.state.value).client.name)
    }

    @Test
    fun `a right code comes with PIN_CLEARED before the newcomer's stream`() {
        runTest { engine.start(config) }
        send(EventType.CLIENT_CONNECTED, 3, s0 = "Mac", s1 = "Mac15,3")
        send(EventType.PIN_SHOWN, 3, i0 = 1234, s0 = "Mac")
        // The native order for a right code: ac_pin_paired clears the code, then the paired client streams.
        send(EventType.PIN_CLEARED, 3)
        send(EventType.CLIENT_PAIRED, 3, s0 = "Mac", s1 = "AA:BB")
        mirror(3)
        assertEquals("Mac", assertIs<ReceiverState.Mirroring>(engine.state.value).client.name)
    }

    @Test
    fun `a stream on another session still ends a braked prompt`() {
        runTest { engine.start(config) }
        send(EventType.CLIENT_CONNECTED, 3, s0 = "Mac", s1 = "Mac15,3")
        send(EventType.CLIENT_REJECTED, 3, i0 = RejectReason.WRONG_PIN.code, i1 = 1, s0 = "Mac")
        assertIs<ReceiverState.PinBraked>(engine.state.value)
        send(EventType.CLIENT_CONNECTED, 4, s0 = "Phone", s1 = "iPhone15,2")
        mirror(4)
        assertEquals("Phone", assertIs<ReceiverState.Mirroring>(engine.state.value).client.name)
    }

    @Test
    fun `the screen under a prompt follows the stream and is never a prompt`() {
        runTest { engine.start(config) }
        assertIs<ReceiverState.Idle>(engine.under.value)
        send(EventType.CLIENT_CONNECTED, 2, s0 = "Phone", s1 = "iPhone15,2")
        mirror(2)
        assertEquals(engine.state.value, engine.under.value, "with no prompt, the screen is the published state")
        send(EventType.PIN_SHOWN, 2, i0 = 1234, s0 = "Mac")
        assertIs<ReceiverState.PinShown>(engine.state.value)
        assertIs<ReceiverState.Mirroring>(engine.under.value)
        send(EventType.VIDEO_STOPPED, 2, i0 = StopReason.CONN_DESTROY.code)
        send(EventType.CONN_CLOSED, 2)
        assertIs<ReceiverState.PinShown>(engine.state.value, "the native engine keeps the code")
        assertIs<ReceiverState.ConnectionLost>(engine.under.value, "the phone left")
        engine.disconnect()
        assertIs<ReceiverState.ConnectionLost>(engine.state.value, "Cancel ends the code")
        assertEquals(engine.state.value, engine.under.value)
    }
}
