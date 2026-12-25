package fr.lunacreatoris.moonie.aircast.engine

import android.graphics.SurfaceTexture
import android.view.Surface
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.Capability
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.PairedDevice
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.RejectReason
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.StreamStats
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.VideoStats
import fr.lunacreatoris.moonie.aircast.nativebridge.NativeConstants
import fr.lunacreatoris.moonie.aircast.testing.FakeAdvertiser
import fr.lunacreatoris.moonie.aircast.testing.FakeEnvironment
import fr.lunacreatoris.moonie.aircast.testing.FakeNativeApi
import fr.lunacreatoris.moonie.aircast.testing.ManualEngineThread
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.flow.toList
import kotlinx.coroutines.launch
import kotlinx.coroutines.test.UnconfinedTestDispatcher
import kotlinx.coroutines.test.runTest
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import kotlin.test.assertEquals
import kotlin.test.assertIs
import kotlin.test.assertNull
import kotlin.test.assertTrue

@OptIn(ExperimentalCoroutinesApi::class)
@RunWith(RobolectricTestRunner::class)
class RealEngineTest {
    private val native = FakeNativeApi()
    private val advertiser = FakeAdvertiser()
    private val thread = ManualEngineThread()
    private val environment = FakeEnvironment()
    private val engine = RealEngine(native, "/data/files", advertiser, environment, thread)

    private val config =
        ReceiverConfig(
            name = "Living room",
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

    private fun started() =
        runTest {
            engine.start(config)
        }

    @Test
    fun `start creates the native engine with the config, then starts it`() {
        started()
        assertEquals(listOf("create(Living room,02:11:22:33:44:55,0,1920,1080,60,33)", "start(42)"), native.calls)
        assertEquals(ReceiverState.Idle("Living room", "192.0.2.20"), engine.state.value)
    }

    @Test
    fun `non-default pairing expiry and offset are passed with reconfigure before start`() {
        runTest { engine.start(config.copy(pairing = PairingExpiry.Forever, avOffsetMs = -40)) }
        assertEquals("reconfigure(Living room,0,1920,1080,60,33,0,-40)", native.calls[1])
        assertEquals("start(42)", native.calls[2])
    }

    @Test
    fun `a library that does not load gives an error state`() {
        native.loads = false
        started()
        assertEquals(ReceiverState.Error(NativeConstants.AC_ERR_UNSUPPORTED), engine.state.value)
        assertTrue(native.calls.isEmpty())
        assertEquals(emptySet(), engine.capabilities)
    }

    @Test
    fun `a refused create or start gives an error state`() {
        native.createResult = 0
        started()
        assertEquals(ReceiverState.Error(NativeConstants.AC_ERR_INVALID), engine.state.value)
        val other = RealEngine(FakeNativeApi().apply { startResult = -5 }, "/f", advertiser, environment, thread)
        runTest { other.start(config) }
        assertEquals(ReceiverState.Error(-5), other.state.value)
    }

    @Test
    fun `PIN flow, then mirroring, then a clean stop`() {
        started()
        send(EventType.CLIENT_CONNECTED, s0 = "Phone", s1 = "iPhone15,2")
        send(EventType.PIN_SHOWN, i0 = 427, i1 = 0, s0 = "Phone")
        val client = ClientInfo("Phone", "iPhone15,2", null)
        assertEquals(ReceiverState.PinShown("0427", client, RealEngine.PIN_LIFETIME_S, 0), engine.state.value)
        thread.advance(3000)
        assertEquals(RealEngine.PIN_LIFETIME_S - 3, (engine.state.value as ReceiverState.PinShown).secondsLeft)
        send(EventType.PIN_SHOWN, i0 = 1234, i1 = 1, s0 = "Phone")
        assertEquals(ReceiverState.PinShown("1234", client, RealEngine.PIN_LIFETIME_S, 1), engine.state.value)
        send(EventType.PIN_CLEARED)
        assertIs<ReceiverState.Idle>(engine.state.value)
        thread.advance(120_000)
        assertIs<ReceiverState.Idle>(engine.state.value, "the countdown stopped with the PIN")
        send(EventType.CLIENT_PAIRED, s0 = "Phone", s1 = "AA:BB")
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H265.nativeValue, i1 = (2532 shl 16) or 1170)
        val paired = client.copy(deviceId = DeviceId("AA:BB"))
        assertEquals(ReceiverState.Mirroring(paired, VideoCodec.H265, 2532, 1170), engine.state.value)
        send(EventType.VIDEO_STOPPED, i0 = StopReason.MIRROR_STOPPED.code)
        assertIs<ReceiverState.Idle>(engine.state.value)
    }

    @Test
    fun `the countdown stops at zero, and the code leaves a grace later`() {
        started()
        send(EventType.PIN_SHOWN, i0 = 1, s0 = "Phone")
        thread.advance(RealEngine.PIN_LIFETIME_S * 1000L + RealEngine.PIN_EXPIRY_GRACE_MS - 1)
        assertEquals(0, (engine.state.value as ReceiverState.PinShown).secondsLeft)
        thread.advance(500_000)
        assertIs<ReceiverState.Idle>(engine.state.value)
    }

    @Test
    fun `a loss while mirroring shows connection lost, which a new client clears`() {
        started()
        send(EventType.CLIENT_CONNECTED, s0 = "Mac", s1 = "Mac14,2")
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)
        send(EventType.VIDEO_STOPPED, i0 = StopReason.WATCHDOG.code)
        assertEquals(ReceiverState.ConnectionLost(ClientInfo("Mac", "Mac14,2", null), StopReason.WATCHDOG), engine.state.value)
        send(EventType.CONN_CLOSED)
        assertIs<ReceiverState.ConnectionLost>(engine.state.value, "the loss stays on screen after the close")
        send(EventType.CLIENT_CONNECTED, session = 4, s0 = "Mac", s1 = "Mac14,2")
        assertIs<ReceiverState.Idle>(engine.state.value)
    }

    @Test
    fun `every loss reason gives connection lost, the others idle`() {
        StopReason.entries.forEach { reason ->
            val n = FakeNativeApi()
            val e = RealEngine(n, "/f", advertiser, environment, thread)
            runTest { e.start(config) }
            n.listener!!.onEvent(EventType.VIDEO_CONFIGURED.code, 1, 1, (640 shl 16) or 480, "", "")
            n.listener!!.onEvent(EventType.VIDEO_STOPPED.code, 1, reason.code, 0, "", "")
            if (reason in RealEngine.LOSS_REASONS) {
                assertIs<ReceiverState.ConnectionLost>(e.state.value, reason.name)
            } else {
                assertIs<ReceiverState.Idle>(e.state.value, reason.name)
            }
        }
        val loss = setOf(StopReason.VIDEO_RESET, StopReason.CONN_DESTROY, StopReason.CONN_RESET, StopReason.WATCHDOG)
        assertEquals(loss, RealEngine.LOSS_REASONS)
    }

    @Test
    fun `ask flow goes through nativeDecide`() {
        started()
        send(EventType.CLIENT_CONNECTED, s0 = "Pad", s1 = "iPad13,1")
        send(EventType.ADMIT_REQUEST, i0 = 9, i1 = 30_000, s0 = "Pad", s1 = "11:22")
        assertEquals(ReceiverState.AskPending(9, ClientInfo("Pad", "iPad13,1", DeviceId("11:22"))), engine.state.value)
        engine.decide(8, true)
        assertIs<ReceiverState.AskPending>(engine.state.value, "another request id leaves the question up")
        engine.decide(9, false)
        assertIs<ReceiverState.Idle>(engine.state.value)
        assertEquals(listOf("decide(8,true)", "decide(9,false)"), native.calls.filter { it.startsWith("decide") })
    }

    @Test
    fun `a rejection closes the question and is reported`() =
        runTest(UnconfinedTestDispatcher()) {
            engine.start(config)
            val events = mutableListOf<EngineEvent>()
            val job = launch { engine.events.toList(events) }
            send(EventType.ADMIT_REQUEST, i0 = 2, s0 = "Pad", s1 = "11:22")
            send(EventType.CLIENT_REJECTED, i0 = RejectReason.TIMEOUT.code, s0 = "Pad", s1 = "11:22")
            assertIs<ReceiverState.Idle>(engine.state.value)
            assertEquals(EngineEvent.ClientRejected(ClientInfo("Pad", "", DeviceId("11:22")), RejectReason.TIMEOUT), events.last())
            job.cancel()
        }

    @Test
    fun `one-off events are mapped`() =
        runTest(UnconfinedTestDispatcher()) {
            engine.start(config)
            val events = mutableListOf<EngineEvent>()
            val job = launch { engine.events.toList(events) }
            send(EventType.STARTED, session = -1, i0 = 7000)
            send(EventType.MDNS_REGISTERED, session = -1, s0 = "_airplay._tcp", s1 = "Living room")
            send(EventType.MDNS_FAILED, session = -1, i0 = -5, s0 = "_raop._tcp")
            send(EventType.CLIENT_CONNECTED, s0 = "Phone", s1 = "M")
            send(EventType.VIDEO_STARTED)
            send(EventType.VIDEO_STOPPED, i0 = 99)
            send(EventType.CONN_CLOSED)
            send(EventType.ERROR, session = -1, i0 = -4, s0 = "disk full")
            native.listener!!.onEvent(200, -1, 0, 0, "", "")
            assertEquals(
                listOf(
                    EngineEvent.Started(7000),
                    EngineEvent.MdnsRegistered("_airplay._tcp", "Living room"),
                    EngineEvent.MdnsFailed("_raop._tcp", -5),
                    EngineEvent.ClientConnected(ClientInfo("Phone", "M", null)),
                    EngineEvent.VideoStarted,
                    EngineEvent.VideoStopped(StopReason.VIDEO_RESET),
                    EngineEvent.ConnectionClosed(3),
                    EngineEvent.Failure(-4, "disk full"),
                ),
                events,
            )
            assertTrue(engine.diagnostics().mdnsRegistered)
            job.cancel()
        }

    @Test
    fun `mDNS requests go to the advertiser and results back to the native engine on the engine thread`() {
        started()
        native.listener!!.mdnsRegister(5, "Living room", "_airplay._tcp", 7000, byteArrayOf())
        assertEquals("_airplay._tcp:Living room:7000", advertiser.registered[5]!!.first)
        advertiser.complete(5, true)
        assertEquals(listOf(5 to true), native.mdnsResults)
        native.listener!!.mdnsUnregister(5)
        assertEquals(listOf(5), advertiser.unregistered)
    }

    @Test
    fun `stop and close run on the engine thread, never twice`() {
        started()
        engine.stop()
        engine.stop()
        assertEquals(1, native.calls.count { it == "stop(42)" })
        assertEquals(2, advertiser.unregisterAllCount)
        engine.close()
        assertEquals("destroy(42)", native.calls.last())
        assertTrue(thread.shutDown)
    }

    @Test
    fun `the surface given before the engine exists is handed over on create, and cleared`() {
        val surface = Surface(SurfaceTexture(1))
        engine.setSurface(surface)
        assertTrue(native.surfaces.isEmpty())
        started()
        assertEquals(listOf<Surface?>(surface), native.surfaces)
        engine.setSurface(null)
        assertEquals(listOf(surface, null), native.surfaces)
    }

    @Test
    fun `controls reach the native engine`() {
        started()
        send(EventType.CLIENT_CONNECTED, session = 6, s0 = "Phone")
        engine.disconnect()
        engine.setMuted(true)
        engine.setAvOffsetMs(-900)
        engine.removeDevice(DeviceId("aa"))
        engine.setBlocked(DeviceId("bb"), true)
        engine.apply(config.copy(name = "Den", hevc = false))
        assertEquals(
            listOf(
                "disconnect(6)",
                "setMuted(true)",
                "setAvOffset(-500)",
                "removePaired(aa)",
                "setBlocked(bb,true)",
                "reconfigure(Den,0,1920,1080,60,32,30,0)",
            ),
            native.calls.drop(2),
        )
        assertEquals("Den", (engine.state.value as ReceiverState.Idle).name)
    }

    @Test
    fun `calls before start are ignored`() {
        engine.disconnect()
        engine.setMuted(true)
        engine.decide(1, true)
        engine.removeDevice(DeviceId("aa"))
        assertTrue(native.calls.isEmpty())
        runTest { assertEquals(emptyList(), engine.pairedDevices()) }
    }

    @Test
    fun `paired devices are parsed from six strings each`() {
        started()
        native.paired = arrayOf("aa", "pk1", "Phone", "100", "0", "0", "bb", "pk2", "Mac", "200", "300", "1", "cc")
        runTest {
            assertEquals(
                listOf(
                    PairedDevice(DeviceId("aa"), "Phone", 100, null, false),
                    PairedDevice(DeviceId("bb"), "Mac", 200, 300, true),
                ),
                engine.pairedDevices(),
            )
        }
    }

    @Test
    fun `capabilities and diagnostics come from the native engine`() {
        native.capabilityBits = Capability.ASK.bit or Capability.NERD_VIDEO.bit
        started()
        assertEquals(setOf(Capability.ASK, Capability.NERD_VIDEO), engine.capabilities)
        val d = engine.diagnostics()
        assertEquals("0.1.0-test", d.appVersion)
        assertEquals(native.versionText, d.nativeVersion)
        assertEquals(config.deviceId, d.deviceId)
        assertEquals("192.0.2.20", d.address)
        assertEquals(true, d.multicastLockHeld)
    }

    private val h265Stats = longArrayOf(2, 2532, 1170, 1000, 990, 7, 5994, 12345, 16700)

    private fun mirroring() {
        started()
        send(EventType.CLIENT_CONNECTED, s0 = "Phone", s1 = "iPhone15,2")
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H265.nativeValue, i1 = (2532 shl 16) or 1170)
    }

    @Test
    fun `video stats are polled once a second while mirroring`() {
        native.videoStatsValues = h265Stats
        mirroring()
        thread.advance(0)
        assertEquals(1, native.videoStatsCalls)
        assertEquals(
            StreamStats(VideoStats(VideoCodec.H265, 2532, 1170, 59.94, 12345, 7, 16.7), audio = null),
            engine.stats.value,
        )
        native.videoStatsValues = longArrayOf(2, 2532, 1170, 1060, 1049, 9, 6000, 9000, 15000)
        thread.advance(999)
        assertEquals(1, native.videoStatsCalls, "not polled before a second has passed")
        thread.advance(1)
        assertEquals(2, native.videoStatsCalls)
        assertEquals(StreamStats(VideoStats(VideoCodec.H265, 2532, 1170, 60.0, 9000, 9, 15.0), null), engine.stats.value)
        thread.advance(3000)
        assertEquals(5, native.videoStatsCalls)
    }

    @Test
    fun `a second video configuration does not start a second poll`() {
        native.videoStatsValues = h265Stats
        mirroring()
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)
        thread.advance(2000)
        assertEquals(3, native.videoStatsCalls)
    }

    @Test
    fun `stats are cleared and polling stops when mirroring stops`() {
        native.videoStatsValues = h265Stats
        mirroring()
        thread.advance(0)
        assertTrue(engine.stats.value?.video != null)
        send(EventType.VIDEO_STOPPED, i0 = StopReason.MIRROR_STOPPED.code)
        assertNull(engine.stats.value)
        val calls = native.videoStatsCalls
        thread.advance(10_000)
        assertEquals(calls, native.videoStatsCalls)
        assertNull(engine.stats.value)
    }

    @Test
    fun `stats are cleared on a loss, a closed connection and a stop`() {
        native.videoStatsValues = h265Stats
        mirroring()
        thread.advance(0)
        send(EventType.VIDEO_STOPPED, i0 = StopReason.WATCHDOG.code)
        assertIs<ReceiverState.ConnectionLost>(engine.state.value)
        assertNull(engine.stats.value)

        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H265.nativeValue, i1 = (2532 shl 16) or 1170)
        thread.advance(0)
        assertTrue(engine.stats.value != null)
        send(EventType.CONN_CLOSED)
        assertNull(engine.stats.value)

        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H265.nativeValue, i1 = (2532 shl 16) or 1170)
        thread.advance(0)
        assertTrue(engine.stats.value != null)
        engine.stop()
        assertNull(engine.stats.value)
        val calls = native.videoStatsCalls
        thread.advance(10_000)
        assertEquals(calls, native.videoStatsCalls)
    }

    @Test
    fun `a newcomer's PIN mid-stream leaves the stats running, and the stream that takes over is polled`() {
        // The PIN is a prompt over the stream, not its end: the first stream plays until the newcomer's starts.
        native.videoStatsValues = h265Stats
        mirroring()
        thread.advance(0)
        // The native engine sends a newcomer's code on the session it runs, the streaming one (emit_pin_step).
        send(EventType.PIN_SHOWN, i0 = 1234, s0 = "Tablet")
        val calls = native.videoStatsCalls
        thread.advance(5000)
        assertTrue(native.videoStatsCalls > calls, "the running stream is still read")
        assertTrue(engine.stats.value?.video != null)
        // A right code: the native engine clears it (ac_pin_paired) before the newcomer streams.
        send(EventType.PIN_CLEARED)
        send(EventType.VIDEO_CONFIGURED, session = 4, i0 = VideoCodec.H265.nativeValue, i1 = (2532 shl 16) or 1170)
        thread.advance(RealEngine.STATS_PERIOD_MS)
        assertEquals(2532, assertIs<ReceiverState.Mirroring>(engine.state.value).width)
        assertTrue(engine.stats.value?.video != null)
    }

    @Test
    fun `no stats are read outside mirroring`() {
        native.videoStatsValues = h265Stats
        started()
        thread.advance(10_000)
        assertEquals(0, native.videoStatsCalls)
        assertNull(engine.stats.value)
    }

    @Test
    fun `an empty or short stats array gives no video figures, and codec 0 falls back to the stream`() {
        mirroring()
        thread.advance(0)
        assertEquals(StreamStats(video = null, audio = null), engine.stats.value)
        native.videoStatsValues = longArrayOf(0, 0, 0, 5, 4, 1, 3000, 800, 2000)
        thread.advance(1000)
        assertEquals(StreamStats(VideoStats(VideoCodec.H265, 2532, 1170, 30.0, 800, 1, 2.0), null), engine.stats.value)
        native.videoStatsValues = longArrayOf(2, 2532)
        thread.advance(1000)
        assertEquals(StreamStats(video = null, audio = null), engine.stats.value)
    }

    @Test
    fun `diagnostics report the native queue's dropped events`() {
        assertEquals(0L, engine.diagnostics().droppedEvents, "no engine yet")
        assertEquals(0, native.droppedEventsCalls)
        native.droppedEventsCount = 17L
        started()
        assertEquals(17L, engine.diagnostics().droppedEvents)
        native.droppedEventsCount = 23L
        assertEquals(23L, engine.diagnostics().droppedEvents)
        engine.close()
        assertEquals(0L, engine.diagnostics().droppedEvents, "the engine is freed")
    }
}
