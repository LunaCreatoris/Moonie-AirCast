package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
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

/**
 * Breaker round 6: round 5 ends a code on screen only with the native PIN_CLEARED or the user's Cancel. Each test
 * states the expected behaviour; a failing test reproduces a hole. A "Pin (passes)" test records an angle that
 * found nothing.
 */
@RunWith(RobolectricTestRunner::class)
class Break6RealEnginePinTest {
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

    // Hole (low): a code whose countdown ran out stays on screen for good when PIN_CLEARED never comes. Since round
    // 5 nothing but PIN_CLEARED or Cancel ends a code, not even a stream, and the app's countdown stops at 0 s and
    // leaves the prompt up. The native engine sends nothing when its ticker thread could not start (ac_create_ex
    // ignores that failure: native test core_break6_create, ticker_failure_is_not_silent), so the TV then shows a
    // dead "0 s" code over the mirror until someone presses Cancel. Expected: once the code's lifetime is well past
    // (twice PIN_LIFETIME_S here), the prompt is gone and the stream under it shows again.
    @Test
    fun `a code past its lifetime does not stay on screen when PIN_CLEARED never comes`() {
        runTest { engine.start(config) }
        send(EventType.CLIENT_CONNECTED, 2, s0 = "Phone", s1 = "iPhone15,2")
        mirror(2)
        send(EventType.PIN_SHOWN, 2, i0 = 1234, s0 = "Mac")
        assertIs<ReceiverState.PinShown>(engine.state.value)
        thread.advance(2L * RealEngine.PIN_LIFETIME_S * 1000L)
        val now = engine.state.value
        assertFalse(
            now is ReceiverState.PinShown,
            "the code is still up ${2 * RealEngine.PIN_LIFETIME_S} s later: $now",
        )
        assertEquals("Phone", assertIs<ReceiverState.Mirroring>(now).client.name)
    }

    // Pin (passes): a restart with a code up (stop, then start) ends the code, and the screen under it is Idle.
    @Test
    fun `a restart with a code up ends it`() {
        runTest { engine.start(config) }
        send(EventType.CLIENT_CONNECTED, 3, s0 = "Mac", s1 = "Mac15,3")
        send(EventType.PIN_SHOWN, 3, i0 = 1234, s0 = "Mac")
        engine.stop()
        assertIs<ReceiverState.Idle>(engine.state.value)
        assertIs<ReceiverState.Idle>(engine.under.value)
        send(EventType.PIN_CLEARED, 0) // the native ac_stop's own PIN_CLEARED, delivered late
        runTest { engine.start(config) }
        assertIs<ReceiverState.Idle>(engine.state.value)
        assertEquals(engine.state.value, engine.under.value)
    }

    // Pin (passes): an access mode change with a code up restarts the native engine, which sends PIN_CLEARED then
    // STARTED: the code ends and the stream under it (gone with the restart) leaves Idle.
    @Test
    fun `an access mode change with a code up ends it`() {
        runTest { engine.start(config) }
        send(EventType.CLIENT_CONNECTED, 2, s0 = "Phone", s1 = "iPhone15,2")
        mirror(2)
        send(EventType.PIN_SHOWN, 2, i0 = 1234, s0 = "Mac")
        engine.apply(config.copy(access = AccessMode.ASK))
        send(EventType.PIN_CLEARED, 0)
        send(EventType.CONN_CLOSED, 2)
        send(EventType.STARTED, 0, i0 = 7000)
        assertIs<ReceiverState.Idle>(engine.state.value)
        assertEquals(engine.state.value, engine.under.value)
    }
}
