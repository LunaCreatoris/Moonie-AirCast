package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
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
import kotlin.test.assertNotNull

/**
 * Breaker tests: a second client arriving while one mirrors. With takeover on, the native core asks (Ask mode)
 * or shows a PIN (PIN mode) for the newcomer on the mirroring session's number, while the first stream goes on.
 */
@RunWith(RobolectricTestRunner::class)
class BreakRealEngineTest {
    private val native = FakeNativeApi()
    private val thread = ManualEngineThread()
    private val engine = RealEngine(native, "/data/files", FakeAdvertiser(), FakeEnvironment(), thread)

    private fun config(access: AccessMode) =
        ReceiverConfig(
            name = "Living room",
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
        session: Int = 1,
        i0: Int = 0,
        i1: Int = 0,
        s0: String = "",
        s1: String = "",
    ) = native.listener!!.onEvent(type.code, session, i0, i1, s0, s1)

    private val mac = ClientInfo("Mac", "Mac14,2", null)
    private val mirroring = ReceiverState.Mirroring(mac, VideoCodec.H264, 1920, 1080)

    private fun mirroringMac(access: AccessMode) {
        runTest { engine.start(config(access)) }
        send(EventType.CLIENT_CONNECTED, s0 = "Mac", s1 = "Mac14,2")
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)
        assertEquals(mirroring, engine.state.value)
    }

    @Test
    fun `break a denied ask from a second client leaves the first stream on screen`() {
        // Expected: the first client still mirrors, so once the question is answered no, Mirroring shows again.
        mirroringMac(AccessMode.ASK)
        send(EventType.ADMIT_REQUEST, i0 = 7, i1 = 30_000, s0 = "Pad", s1 = "11:22")
        engine.decide(7, false)
        send(EventType.CLIENT_REJECTED, i0 = RejectReason.DENIED.code, s0 = "Pad", s1 = "11:22")
        assertEquals(mirroring, engine.state.value)
        thread.advance(RealEngine.STATS_PERIOD_MS)
        assertNotNull(engine.stats.value, "the stats of the running stream keep coming")
    }

    @Test
    fun `break an ask from a second client that times out leaves the first stream on screen`() {
        // Expected: a request refused by the native timeout does not end the stream that still plays.
        mirroringMac(AccessMode.ASK)
        send(EventType.ADMIT_REQUEST, i0 = 8, i1 = 30_000, s0 = "Pad", s1 = "11:22")
        send(EventType.CLIENT_REJECTED, i0 = RejectReason.TIMEOUT.code, s0 = "Pad", s1 = "11:22")
        assertEquals(mirroring, engine.state.value)
    }

    @Test
    fun `break a PIN for a second client that clears leaves the first stream on screen`() {
        // Expected: a newcomer's PIN that expires (or is cancelled) gives the screen back to the running stream.
        mirroringMac(AccessMode.PIN)
        send(EventType.PIN_SHOWN, i0 = 1234, s0 = "Pad")
        send(EventType.PIN_CLEARED)
        assertEquals(mirroring, engine.state.value)
    }
}
