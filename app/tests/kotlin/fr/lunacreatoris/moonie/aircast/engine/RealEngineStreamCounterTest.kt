package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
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

/** The engine's count of stream sessions ([StreamCounter]): what starts a session, and what stays in it. */
@RunWith(RobolectricTestRunner::class)
class RealEngineStreamCounterTest {
    private val native = FakeNativeApi()
    private val thread = ManualEngineThread()
    private val engine = RealEngine(native, "/data/files", FakeAdvertiser(), FakeEnvironment(), thread)

    private val config =
        ReceiverConfig(
            name = "Den",
            deviceId = DeviceId("02:11:22:33:44:55"),
            access = AccessMode.OPEN,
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

    private fun mirror(
        session: Int,
        width: Int = 1920,
    ) = send(EventType.VIDEO_CONFIGURED, session, i0 = VideoCodec.H264.nativeValue, i1 = (width shl 16) or 1080)

    private val count get() = engine.streams.value

    @Test
    fun `a stream from no stream, a stop and start, and a takeover each start a session`() {
        runTest { engine.start(config) }
        assertEquals(0L, count, "no stream yet")
        send(EventType.CLIENT_CONNECTED, 3, s0 = "iPhone", s1 = "iPhone15,2")
        assertEquals(0L, count, "a connection is no stream")
        mirror(3)
        assertEquals(1L, count)
        send(EventType.VIDEO_STOPPED, 3, i0 = StopReason.MIRROR_STOPPED.code)
        mirror(3)
        assertEquals(2L, count, "the same client starting again")
        send(EventType.CONN_CLOSED, 3)
        send(EventType.CLIENT_CONNECTED, 4, s0 = "iPhone", s1 = "iPhone15,2")
        mirror(4)
        assertEquals(3L, count, "another phone of the same name and model")
    }

    @Test
    fun `a new picture size and audio beside the mirror stay in the session`() {
        runTest { engine.start(config) }
        send(EventType.CLIENT_CONNECTED, 3, s0 = "iPhone", s1 = "iPhone15,2")
        mirror(3)
        mirror(3, width = 1280)
        send(EventType.AUDIO_STARTED, 3, i0 = 0, i1 = 1)
        assertEquals(1L, count)
    }
}
