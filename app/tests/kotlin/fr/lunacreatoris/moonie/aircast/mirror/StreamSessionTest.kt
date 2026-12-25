package fr.lunacreatoris.moonie.aircast.mirror

import android.os.Looper
import androidx.test.core.app.ApplicationProvider
import fr.lunacreatoris.moonie.aircast.AppGraph
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.engine.RealEngine
import fr.lunacreatoris.moonie.aircast.testing.FakeAdvertiser
import fr.lunacreatoris.moonie.aircast.testing.FakeEngine
import fr.lunacreatoris.moonie.aircast.testing.FakeEnvironment
import fr.lunacreatoris.moonie.aircast.testing.FakeNativeApi
import fr.lunacreatoris.moonie.aircast.testing.ManualEngineThread
import kotlinx.coroutines.test.runTest
import org.junit.After
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertIs
import kotlin.test.assertNull
import kotlin.test.assertSame
import kotlin.test.assertTrue

/** The stream's session as the process keeps it: the screen under a prompt, the session's bounds and its mute. */
@RunWith(RobolectricTestRunner::class)
class StreamSessionTest {
    private val phone = ClientInfo("Phone", "iPhone", null)
    private val pad = ClientInfo("Pad", "iPad", null)
    private val idle = ReceiverState.Idle("Den", null)
    private val mirror = ReceiverState.Mirroring(phone, VideoCodec.H264, 1920, 1080)
    private val pin = ReceiverState.PinShown("1234", pad, 60, 0)

    @After
    fun tearDown() = AppGraph.reset()

    @Test
    fun `a prompt keeps the screen under it`() {
        val session = StreamSession()
        assertNull(session.under)
        session.observe(pin)
        assertNull(session.under, "a prompt is never the screen under")
        session.observe(mirror)
        session.observe(pin)
        assertSame(mirror, session.under)
    }

    @Test
    fun `a session starts with a stream and lasts through prompts`() {
        val session = StreamSession()
        session.observe(idle)
        assertEquals(0L, session.id)
        session.observe(mirror)
        val first = session.id
        assertTrue(first > 0)
        session.observe(pin)
        session.observe(mirror)
        assertEquals(first, session.id, "the same client streaming is the same session")
    }

    @Test
    fun `a stop, another client or a stream again starts a new session, unmuted`() {
        val session = StreamSession()
        session.observe(mirror)
        val first = session.id
        session.setMuted(session.id, true)
        session.observe(ReceiverState.Mirroring(pad, VideoCodec.H264, 1920, 1080))
        assertTrue(session.id > first, "another client")
        assertFalse(session.muted)
        val second = session.id
        session.setMuted(session.id, true)
        session.observe(ReceiverState.ConnectionLost(pad, StopReason.WATCHDOG))
        session.observe(ReceiverState.Mirroring(pad, VideoCodec.H264, 1920, 1080))
        assertTrue(session.id > second, "the same client after a stop")
        assertFalse(session.muted)
    }

    @Test
    fun `the engine is unmuted once per session, whatever the number of compositions`() {
        val session = StreamSession()
        assertFalse(session.takeUnmute(session.id), "no stream yet")
        session.observe(mirror)
        val id = session.id
        assertTrue(session.takeUnmute(id))
        assertFalse(session.takeUnmute(id), "a composition made again keeps the mute")
        session.observe(idle)
        session.observe(mirror)
        assertFalse(session.takeUnmute(id), "an older session's composition never unmutes the new one")
        assertTrue(session.takeUnmute(session.id))
    }

    @Test
    fun `the process session follows the engine with no activity`() {
        val engine = FakeEngine()
        AppGraph.engineFactory = { engine }
        val session = AppGraph.streamSession(ApplicationProvider.getApplicationContext())
        assertSame(session, AppGraph.streamSession(ApplicationProvider.getApplicationContext()))
        engine.mutableState.value = mirror
        shadowOf(Looper.getMainLooper()).idle()
        val first = session.id
        session.setMuted(session.id, true)
        engine.mutableState.value = idle
        shadowOf(Looper.getMainLooper()).idle()
        engine.mutableState.value = pin
        shadowOf(Looper.getMainLooper()).idle()
        assertSame(idle, session.under, "the mirror that ended is not drawn under the prompt")
        engine.mutableState.value = mirror
        shadowOf(Looper.getMainLooper()).idle()
        assertTrue(session.id > first, "the stream that ended while no activity ran is a session of its own")
        assertFalse(session.muted)
    }

    @Test
    fun `with the engine's count, the count alone tells sessions apart`() {
        val session = StreamSession()
        session.observeStream(0)
        session.observe(mirror)
        assertEquals(0L, session.id, "the state starts no session once the engine counts them")
        session.observeStream(1)
        assertEquals(1L, session.id)
        session.setMuted(1, true)
        session.observe(ReceiverState.Mirroring(pad, VideoCodec.H264, 1920, 1080))
        assertEquals(1L, session.id, "a change of client in the state is not counted twice")
        assertTrue(session.muted)
        session.observeStream(1)
        assertTrue(session.muted, "the same count again is the same session")
        session.observeStream(3)
        assertEquals(3L, session.id, "two sessions in one turn: the newest one")
        assertFalse(session.muted)
        assertTrue(session.takeUnmute(3))
    }

    @Test
    fun `a mute written for an older session changes nothing`() {
        val session = StreamSession()
        session.observe(mirror)
        val first = session.id
        session.observe(ReceiverState.Mirroring(pad, VideoCodec.H264, 1920, 1080))
        session.setMuted(first, true)
        assertFalse(session.muted)
        session.setMuted(session.id, true)
        assertTrue(session.muted)
    }

    @Test
    fun `the engine's screen moves the screen under a prompt that stays`() {
        val session = StreamSession()
        session.observeUnder(mirror)
        session.observe(mirror)
        session.observe(pin)
        assertSame(mirror, session.under)
        session.observeUnder(idle)
        session.observe(pin)
        assertSame(idle, session.under, "the stream under the code ended")
        session.observeUnder(pin)
        assertSame(idle, session.under, "a prompt is never the screen under")
    }

    @Test
    fun `with the engine's screen fed, a late state from another collector never moves the screen under`() {
        val session = StreamSession()
        session.observeUnder(mirror)
        session.observe(mirror)
        // The stream ends under a kept PIN: the screen feed has the newer word...
        session.observeUnder(idle)
        // ...and the state collector, behind it, still delivers the mirror it saw before the prompt.
        session.observe(mirror)
        assertSame(idle, session.under, "a stale state does not bring an ended stream back")
        session.observe(pin)
        assertSame(idle, session.under)
        // The session count still follows the states when the engine gives no count.
        val next = ReceiverState.Mirroring(pad, VideoCodec.H264, 1920, 1080)
        val before = session.id
        session.observeUnder(next)
        session.observe(next)
        assertSame(next, session.under)
        assertEquals(before + 1, session.id)
    }

    @Test
    fun `the process session follows the real engine's screen under a kept PIN`() {
        val native = FakeNativeApi()
        val engine = RealEngine(native, "/data/files", FakeAdvertiser(), FakeEnvironment(), ManualEngineThread())
        AppGraph.engineFactory = { engine }
        val session = AppGraph.streamSession(ApplicationProvider.getApplicationContext())
        runTest { engine.start(pinConfig) }

        fun send(
            type: EventType,
            i0: Int = 0,
            i1: Int = 0,
            s0: String = "",
        ) {
            native.listener!!.onEvent(type.code, 2, i0, i1, s0, "")
            shadowOf(Looper.getMainLooper()).idle()
        }
        send(EventType.CLIENT_CONNECTED, s0 = "Phone")
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)
        send(EventType.PIN_SHOWN, i0 = 1234, s0 = "Mac")
        assertIs<ReceiverState.Mirroring>(session.under)
        send(EventType.VIDEO_STOPPED, i0 = StopReason.CONN_DESTROY.code)
        send(EventType.CONN_CLOSED)
        assertIs<ReceiverState.PinShown>(engine.state.value)
        assertFalse(session.under is ReceiverState.Mirroring, "the phone left: no stream under the code")
    }

    private val pinConfig =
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
}
