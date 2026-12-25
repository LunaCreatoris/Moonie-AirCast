package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.RejectReason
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
import kotlin.test.assertFalse
import kotlin.test.assertIs

/** Cancel on a code tells the native engine (ac_pin_cancel), and a code past its lifetime leaves the screen. */
@RunWith(RobolectricTestRunner::class)
class RealEnginePinCancelTest {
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
    fun `Cancel on a code with no stream cancels the code, then drops the client`() {
        runTest { engine.start(config) }
        send(EventType.CLIENT_CONNECTED, 5, s0 = "Mac")
        send(EventType.PIN_SHOWN, 5, i0 = 42, s0 = "Mac")
        engine.disconnect()
        assertIs<ReceiverState.Idle>(engine.state.value)
        assertEquals(listOf("pinCancel(42)", "disconnect(5)"), native.calls.drop(2))
    }

    @Test
    fun `Cancel on a newcomer's code over a stream cancels the code and keeps the stream`() {
        runTest { engine.start(config) }
        send(EventType.CLIENT_CONNECTED, 2, s0 = "Phone", s1 = "iPhone15,2")
        mirror(2)
        send(EventType.PIN_SHOWN, 2, i0 = 1234, s0 = "Mac")
        engine.disconnect()
        assertEquals("Phone", assertIs<ReceiverState.Mirroring>(engine.state.value).client.name)
        assertEquals(listOf("pinCancel(42)"), native.calls.drop(2))
    }

    @Test
    fun `closing a brake card cancels no code`() {
        runTest { engine.start(config) }
        send(EventType.CLIENT_CONNECTED, 6, s0 = "Mac")
        send(EventType.CLIENT_REJECTED, 6, i0 = RejectReason.WRONG_PIN.code, i1 = 1, s0 = "Mac")
        assertIs<ReceiverState.PinBraked>(engine.state.value)
        engine.disconnect()
        assertFalse(native.calls.any { it.startsWith("pinCancel") }, "${native.calls}")
        assertEquals("disconnect(6)", native.calls.last())
    }

    @Test
    fun `a code at 0 s stays up for the grace, then leaves without a native call`() {
        runTest { engine.start(config) }
        send(EventType.CLIENT_CONNECTED, 3, s0 = "Mac")
        send(EventType.PIN_SHOWN, 3, i0 = 1234, s0 = "Mac")
        thread.advance(RealEngine.PIN_LIFETIME_S * 1000L)
        assertEquals(0, assertIs<ReceiverState.PinShown>(engine.state.value).secondsLeft)
        thread.advance(RealEngine.PIN_EXPIRY_GRACE_MS - 1)
        assertIs<ReceiverState.PinShown>(engine.state.value, "the native PIN_CLEARED may still come")
        thread.advance(1)
        assertIs<ReceiverState.Idle>(engine.state.value)
        assertEquals(2, native.calls.size, "no native call: ${native.calls}")
        send(EventType.PIN_CLEARED, 3) // the native one, late: nothing to end
        assertIs<ReceiverState.Idle>(engine.state.value)
    }

    @Test
    fun `a new code shown at 0 s gets its own full lifetime`() {
        runTest { engine.start(config) }
        send(EventType.CLIENT_CONNECTED, 3, s0 = "Mac")
        send(EventType.PIN_SHOWN, 3, i0 = 1234, s0 = "Mac")
        thread.advance(RealEngine.PIN_LIFETIME_S * 1000L)
        send(EventType.PIN_CLEARED, 3)
        send(EventType.PIN_SHOWN, 3, i0 = 5678, s0 = "Mac")
        thread.advance(RealEngine.PIN_EXPIRY_GRACE_MS)
        val now = assertIs<ReceiverState.PinShown>(engine.state.value)
        assertEquals("5678", now.pin)
        assertEquals(RealEngine.PIN_LIFETIME_S - 2, now.secondsLeft)
    }
}
