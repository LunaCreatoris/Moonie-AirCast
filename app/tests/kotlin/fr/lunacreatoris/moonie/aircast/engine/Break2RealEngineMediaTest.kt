package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.AudioCodec
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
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
 * Breaker round 2 on the audio event mapping of [RealEngine] (audio only, prompts for a second
 * client). Every test here reproduces a hole: it fails on the code as it stands and describes what should happen.
 */
@RunWith(RobolectricTestRunner::class)
class Break2RealEngineMediaTest {
    private val native = FakeNativeApi()
    private val thread = ManualEngineThread()
    private val engine = RealEngine(native, "/data/files", FakeAdvertiser(), FakeEnvironment(), thread)
    private val phone = ClientInfo("Phone", "iPhone15,2", null)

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
        session: Int = 3,
        i0: Int = 0,
        i1: Int = 0,
        s0: String = "",
        s1: String = "",
    ) = native.listener!!.onEvent(type.code, session, i0, i1, s0, s1)

    private fun started(access: AccessMode = AccessMode.OPEN) {
        runTest { engine.start(config(access)) }
        send(EventType.CLIENT_CONNECTED, s0 = "Phone", s1 = "iPhone15,2")
    }

    private fun audioStarts() = send(EventType.AUDIO_STARTED, i0 = AudioCodec.ALAC.nativeValue, i1 = 0)

    // Hole: disconnect() only treats Mirroring as "a stream under the prompt" (`overStream = screen is
    // ReceiverState.Mirroring`). Cancel on a newcomer's PIN while the first client plays AirPlay music disconnects
    // the current session, which is the music's: the music stops for someone who never asked.
    @Test
    fun `break2 Cancel on a newcomer's PIN over AirPlay music never drops the music`() {
        started(AccessMode.PIN)
        audioStarts()
        send(EventType.PIN_SHOWN, i0 = 1234, s0 = "Pad")
        assertIs<ReceiverState.PinShown>(engine.state.value)
        engine.disconnect()
        assertIs<ReceiverState.AudioOnly>(engine.state.value)
        assertFalse(native.calls.any { it.startsWith("disconnect") }, "the music's session is not dropped: ${native.calls}")
    }

    // Hole: ADMIT_REQUEST keeps the newcomer apart (pendingClient) only when the screen is Mirroring
    // (isStreaming). Over AirPlay music the newcomer overwrites clients[session]; after a No, the music's client
    // is named after the refused newcomer.
    @Test
    fun `break2 a refused newcomer over AirPlay music does not rename the music's client`() {
        started(AccessMode.ASK)
        audioStarts()
        send(EventType.ADMIT_REQUEST, i0 = 3, i1 = 30_000, s0 = "Pad", s1 = "11:22")
        engine.decide(3, false)
        assertEquals(phone, assertIs<ReceiverState.AudioOnly>(engine.state.value).client)
    }
}
