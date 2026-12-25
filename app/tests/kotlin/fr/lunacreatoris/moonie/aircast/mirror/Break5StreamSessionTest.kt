package fr.lunacreatoris.moonie.aircast.mirror

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.engine.RealEngine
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

/** Breaker round 5: what the app sees under the newcomer's PIN that round 4 keeps once the stream has left. */
@RunWith(RobolectricTestRunner::class)
class Break5StreamSessionTest {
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
        i0: Int = 0,
        i1: Int = 0,
        s0: String = "",
        s1: String = "",
    ) {
        native.listener!!.onEvent(type.code, 2, i0, i1, s0, s1)
        session.observeUnder(engine.under.value)
        session.observe(engine.state.value)
        session.observeStream(engine.streams.value)
    }

    private val session = StreamSession()

    // Hole (low): round 4 keeps a newcomer's PIN up when the streaming client's last connection closes, for up to
    // the PIN's lifetime, but RealEngine only publishes the prompt (prompt ?: screen): the end of the stream under
    // it (VIDEO_STOPPED then CONN_CLOSED, which idleUnder() turns into Idle) is never published. StreamSession keeps
    // the last state that was not a prompt, so the app goes on drawing the gone client's mirror under the code:
    // MirrorActivity keeps the screen on (under is Mirroring), ReceiverApp keeps the stream layer and its controls,
    // and the connection loss that would show with no prompt is hidden. Before round 4 the PIN went with the
    // connection and Idle was published at once. The app has no way to learn what is under the prompt.
    @Test
    fun `the screen under a kept PIN no longer shows a stream whose client left`() {
        runTest { engine.start(config) }
        send(EventType.CLIENT_CONNECTED, s0 = "Phone", s1 = "iPhone15,2")
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)
        assertIs<ReceiverState.Mirroring>(session.under)
        send(EventType.PIN_SHOWN, i0 = 1234, s0 = "Mac")
        send(EventType.VIDEO_STOPPED, i0 = StopReason.CONN_DESTROY.code)
        send(EventType.CONN_CLOSED)
        assertEquals("1234", assertIs<ReceiverState.PinShown>(engine.state.value, "round 4: the code stays").pin)
        assertFalse(
            session.under is ReceiverState.Mirroring,
            "the phone left: nothing mirrors under the code any more (screen kept on, stream controls shown)",
        )
    }
}
