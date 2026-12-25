package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.nativebridge.NativeConstants
import fr.lunacreatoris.moonie.aircast.testing.FakeAdvertiser
import fr.lunacreatoris.moonie.aircast.testing.FakeEnvironment
import fr.lunacreatoris.moonie.aircast.testing.FakeNativeApi
import fr.lunacreatoris.moonie.aircast.testing.ManualEngineThread
import kotlinx.coroutines.runBlocking
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import kotlin.test.assertEquals
import kotlin.test.assertIs
import kotlin.test.assertNull
import kotlin.test.assertTrue

/**
 * The restart behind the quick menu's and the "No picture yet" card's Restart: stop, then start on the same
 * engine. The native engine is kept (never destroyed and created again), so its paired devices, the pairing
 * expiry and the A/V offset stay; it listens and publishes itself anew.
 */
@RunWith(RobolectricTestRunner::class)
class RealEngineRestartTest {
    private val native = FakeNativeApi()
    private val advertiser = FakeAdvertiser()
    private val thread = ManualEngineThread()
    private val engine = RealEngine(native, "/data/files", advertiser, FakeEnvironment(), thread)

    private val config =
        ReceiverConfig(
            name = "Living room",
            deviceId = DeviceId("02:11:22:33:44:55"),
            access = AccessMode.ASK,
            pairing = PairingExpiry.Forever,
            takeover = true,
            maxWidth = 1920,
            maxHeight = 1080,
            maxFps = 60,
            hevc = true,
            avOffsetMs = 40,
        )

    private fun send(
        type: EventType,
        session: Int = 3,
        i0: Int = 0,
        i1: Int = 0,
        s0: String = "",
        s1: String = "",
    ) = native.listener!!.onEvent(type.code, session, i0, i1, s0, s1)

    private fun restart() {
        engine.stop()
        runBlocking { engine.start(config) }
    }

    /** A Mac connected and its stream configured, but no frame shown: the case Restart is for. */
    private fun blackStream() {
        send(EventType.CLIENT_CONNECTED, s0 = "MacBook Pro", s1 = "Mac15,7")
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)
        assertIs<ReceiverState.Mirroring>(engine.state.value)
    }

    @Test
    fun `restart stops the native engine, then starts the same one again`() {
        runBlocking { engine.start(config) }
        blackStream()
        native.calls.clear()
        restart()
        assertEquals(listOf("stop(42)", "start(42)"), native.calls, "no destroy and no second create")
        assertEquals(1, advertiser.unregisterAllCount, "the old mDNS records are withdrawn")
    }

    @Test
    fun `the state goes back to Idle, under the configured name, with no stream left`() {
        runBlocking { engine.start(config) }
        blackStream()
        thread.advance(0)
        engine.stop()
        assertEquals(ReceiverState.Idle("Living room", "192.0.2.20"), engine.state.value)
        assertNull(engine.stats.value)
        runBlocking { engine.start(config) }
        assertEquals(ReceiverState.Idle("Living room", "192.0.2.20"), engine.state.value)
        assertNull(engine.stats.value)
    }

    @Test
    fun `after a restart the receiver publishes itself again and its mDNS results reach the native engine`() {
        runBlocking { engine.start(config) }
        val first = native.listener
        restart()
        assertTrue(native.listener === first, "the same listener is handed to nativeStart again")
        native.listener!!.mdnsRegister(9, "Living room", "_airplay._tcp", 7000, byteArrayOf())
        assertEquals("_airplay._tcp:Living room:7000", advertiser.registered[9]!!.first)
        advertiser.complete(9, true)
        assertEquals(listOf(9 to true), native.mdnsResults)
        send(EventType.MDNS_REGISTERED, s0 = "_airplay._tcp", s1 = "Living room")
        assertTrue(engine.diagnostics().mdnsRegistered)
    }

    @Test
    fun `a restart loses no setting, and the paired devices are still listed`() {
        runBlocking { engine.start(config) }
        native.paired = arrayOf("AA:BB", "pk", "MacBook Pro", "1767225600", "0", "0")
        restart()
        assertEquals(DeviceId("02:11:22:33:44:55"), engine.diagnostics().deviceId)
        assertEquals(listOf("MacBook Pro"), runBlocking { engine.pairedDevices() }.map { it.name })
        // The pairing expiry, the access mode and the A/V offset were given at the first start and stay in the
        // native engine: the restart neither destroys it nor reconfigures it with anything else.
        assertEquals(1, native.calls.count { it.startsWith("reconfigure(") })
        val expected = "reconfigure(Living room,${AccessMode.ASK.nativeValue},1920,1080,60,${RealEngine.flags(config)},0,40)"
        assertEquals(expected, native.calls[1])
        engine.apply(config)
        assertEquals(1, native.calls.count { it.startsWith("reconfigure(") }, "the same config applied again is a no-op")
    }

    @Test
    fun `the reconnecting client streams again after the restart`() {
        runBlocking { engine.start(config) }
        blackStream()
        restart()
        send(EventType.CLIENT_CONNECTED, session = 4, s0 = "MacBook Pro", s1 = "Mac15,7")
        send(EventType.VIDEO_CONFIGURED, session = 4, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)
        assertEquals("MacBook Pro", (engine.state.value as ReceiverState.Mirroring).client.name)
        native.videoStatsValues = LongArray(NativeConstants.VIDEO_STATS_COUNT).also { it[NativeConstants.STAT_FPS_X100] = 6000 }
        thread.advance(0)
        val video = engine.stats.value?.video
        assertEquals(60.0, video?.framesPerSecond)
    }

    @Test
    fun `a restart of an engine that failed to start tries again`() {
        native.startResult = NativeConstants.AC_ERR_STATE
        runBlocking { engine.start(config) }
        assertEquals(ReceiverState.Error(NativeConstants.AC_ERR_STATE), engine.state.value)
        native.startResult = NativeConstants.AC_OK
        restart()
        assertEquals(ReceiverState.Idle("Living room", "192.0.2.20"), engine.state.value)
    }
}
