package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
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
import kotlin.test.assertFalse
import kotlin.test.assertIs
import kotlin.test.assertNotNull

/**
 * A prompt for a second client (Ask, PIN) is a layer over the running stream: it never replaces the stream, and
 * ending it shows the stream again.
 */
@RunWith(RobolectricTestRunner::class)
class RealEngineTakeoverTest {
    private val native = FakeNativeApi()
    private val thread = ManualEngineThread()
    private val engine = RealEngine(native, "/data/files", FakeAdvertiser(), FakeEnvironment(), thread)

    private fun config(access: AccessMode) =
        ReceiverConfig(
            name = "Den",
            deviceId = DeviceId("02:11:22:33:44:55"),
            access = access,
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
    ) = native.listener!!.onEvent(type.code, 2, i0, i1, s0, s1)

    private val mac = ClientInfo("Mac", "Mac14,2", null)
    private val mirroring = ReceiverState.Mirroring(mac, VideoCodec.H264, 1920, 1080)

    private fun mirroringMac(access: AccessMode) {
        runTest { engine.start(config(access)) }
        send(EventType.CLIENT_CONNECTED, s0 = "Mac", s1 = "Mac14,2")
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)
        assertEquals(mirroring, engine.state.value)
    }

    @Test
    fun `stats keep coming while a question for a newcomer is up`() {
        mirroringMac(AccessMode.ASK)
        send(EventType.ADMIT_REQUEST, i0 = 3, i1 = 30_000, s0 = "Pad", s1 = "11:22")
        assertEquals(ReceiverState.AskPending(3, ClientInfo("Pad", "", DeviceId("11:22")), 30_000), engine.state.value)
        thread.advance(RealEngine.STATS_PERIOD_MS)
        assertNotNull(engine.stats.value)
    }

    @Test
    fun `a newcomer's request keeps the mirroring client's name, and an admitted one names the next stream`() {
        mirroringMac(AccessMode.ASK)
        send(EventType.ADMIT_REQUEST, i0 = 3, i1 = 30_000, s0 = "Pad", s1 = "11:22")
        engine.decide(3, true)
        assertEquals(mirroring, engine.state.value, "the first stream shows until the newcomer's starts")
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H264.nativeValue, i1 = (1280 shl 16) or 720)
        assertEquals("Pad", assertIs<ReceiverState.Mirroring>(engine.state.value).client.name)
    }

    @Test
    fun `Cancel on a newcomer's PIN ends only that PIN, never the running stream`() {
        mirroringMac(AccessMode.PIN)
        send(EventType.PIN_SHOWN, i0 = 1234, s0 = "Pad")
        assertEquals(ClientInfo("Pad", "", null), assertIs<ReceiverState.PinShown>(engine.state.value).client)
        engine.disconnect()
        assertEquals(mirroring, engine.state.value)
        assertFalse(native.calls.any { it.startsWith("disconnect") }, "the mirroring session is not dropped")
        send(EventType.PIN_CLEARED)
        assertEquals(mirroring, engine.state.value)
    }

    @Test
    fun `the PIN countdown runs over the stream, and its end gives the stream back`() {
        mirroringMac(AccessMode.PIN)
        send(EventType.PIN_SHOWN, i0 = 1234, s0 = "Pad")
        thread.advance(1000L)
        assertEquals(RealEngine.PIN_LIFETIME_S - 1, assertIs<ReceiverState.PinShown>(engine.state.value).secondsLeft)
        send(EventType.PIN_CLEARED)
        assertEquals(mirroring, engine.state.value)
    }

    @Test
    fun `a stream lost under a question shows connection lost once the question ends`() {
        mirroringMac(AccessMode.ASK)
        send(EventType.ADMIT_REQUEST, i0 = 3, i1 = 30_000, s0 = "Pad", s1 = "11:22")
        send(EventType.VIDEO_STOPPED, i0 = StopReason.WATCHDOG.code)
        assertIs<ReceiverState.AskPending>(engine.state.value, "the question stays up")
        engine.decide(3, false)
        assertEquals(ReceiverState.ConnectionLost(mac, StopReason.WATCHDOG), engine.state.value)
    }

    // The native engine keeps a code on screen when the last connection closes (ac_core_conn_destroy): it goes
    // when it is used, expires or is cleared. The streaming client leaving under a newcomer's PIN ends the stream,
    // never the code.
    @Test
    fun `a newcomer's PIN stays up when the streaming client leaves`() {
        mirroringMac(AccessMode.PIN)
        send(EventType.PIN_SHOWN, i0 = 1234, s0 = "Pad")
        send(EventType.CONN_CLOSED)
        assertEquals("1234", assertIs<ReceiverState.PinShown>(engine.state.value, "the code stays").pin)
        thread.advance(1000L)
        assertEquals(RealEngine.PIN_LIFETIME_S - 1, assertIs<ReceiverState.PinShown>(engine.state.value).secondsLeft)
        send(EventType.PIN_CLEARED)
        assertIs<ReceiverState.Idle>(engine.state.value, "the stream that left is not shown again")
        thread.advance(RealEngine.STATS_PERIOD_MS)
        assertEquals(null, engine.stats.value, "no stats for a stream that left")
    }

    @Test
    fun `a stream lost under a newcomer's PIN stays lost once its connection closes`() {
        mirroringMac(AccessMode.PIN)
        send(EventType.PIN_SHOWN, i0 = 1234, s0 = "Pad")
        send(EventType.VIDEO_STOPPED, i0 = StopReason.CONN_DESTROY.code)
        send(EventType.CONN_CLOSED)
        assertIs<ReceiverState.PinShown>(engine.state.value, "the code stays")
        send(EventType.PIN_CLEARED)
        assertEquals(ReceiverState.ConnectionLost(mac, StopReason.CONN_DESTROY), engine.state.value)
    }

    @Test
    fun `the stream's own Disconnect still drops the mirroring client`() {
        mirroringMac(AccessMode.PIN)
        engine.disconnect()
        assertEquals("disconnect(2)", native.calls.last())
    }
}
