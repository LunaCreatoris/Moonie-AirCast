package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.AudioCodec
import fr.lunacreatoris.moonie.aircast.core.AudioMetadata
import fr.lunacreatoris.moonie.aircast.core.AudioStats
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.ui.AudioProgress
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
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertIs
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** The audio events (audio, track, cover) as [RealEngine] maps them into states, events and stats. */
@OptIn(ExperimentalCoroutinesApi::class)
@RunWith(RobolectricTestRunner::class)
class RealEngineMediaTest {
    private val native = FakeNativeApi()
    private val thread = ManualEngineThread()
    private val engine = RealEngine(native, "/data/files", FakeAdvertiser(), FakeEnvironment(), thread)
    private val phone = ClientInfo("Phone", "iPhone15,2", null)

    private val config =
        ReceiverConfig(
            name = "Living room",
            deviceId = DeviceId("02:11:22:33:44:55"),
            access = AccessMode.OPEN,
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

    private fun started() {
        runTest { engine.start(config) }
        send(EventType.CLIENT_CONNECTED, s0 = "Phone", s1 = "iPhone15,2")
    }

    private fun audioOnly(): ReceiverState.AudioOnly = assertIs(engine.state.value)

    private fun events(block: () -> Unit): List<EngineEvent> {
        val seen = mutableListOf<EngineEvent>()
        runTest(UnconfinedTestDispatcher()) {
            val job = launch { engine.events.toList(seen) }
            block()
            job.cancel()
        }
        return seen
    }

    // ---- Audio only ------------------------------------------------------------------------------------------

    @Test
    fun `audio only shows the audio screen with the track, cover, progress and pause`() {
        started()
        native.metadataValues = arrayOf("Night Drive", "The Band", "Late Hours")
        val seen =
            events {
                send(EventType.AUDIO_STARTED, i0 = AudioCodec.ALAC.nativeValue, i1 = 0)
            }
        assertEquals(listOf<EngineEvent>(EngineEvent.AudioStarted(AudioCodec.ALAC, withVideo = false)), seen)
        assertEquals(ReceiverState.AudioOnly(phone, null, null), engine.state.value)

        send(EventType.AUDIO_METADATA, i0 = 1, s0 = "Night Drive", s1 = "The Band")
        assertEquals(AudioMetadata("Night Drive", "The Band", "Late Hours"), audioOnly().metadata)
        assertEquals(1, native.metadataCalls, "the full text, album included, is read once per change")

        val jpeg = byteArrayOf(0xFF.toByte(), 0xD8.toByte(), 1, 2)
        native.coverValue = jpeg
        send(EventType.COVER_ART, i0 = jpeg.size, i1 = 4)
        assertContentEquals(jpeg, audioOnly().coverArt)

        send(EventType.AUDIO_PROGRESS, i0 = 84_000, i1 = 215_000)
        assertEquals(AudioProgress(84_000, 215_000), audioOnly().progress)
        send(EventType.AUDIO_PAUSED, i0 = 1)
        assertTrue(audioOnly().paused)
        assertEquals(AudioProgress(84_000, 215_000), audioOnly().progress, "the paused position stays")
        send(EventType.AUDIO_PAUSED, i0 = 0)
        assertEquals(false, audioOnly().paused)
    }

    @Test
    fun `a track sent before the audio starts is shown once it starts`() {
        started()
        native.metadataValues = arrayOf("Intro", "", "")
        send(EventType.AUDIO_METADATA, i0 = 1, s0 = "Intro")
        assertIs<ReceiverState.Idle>(engine.state.value)
        send(EventType.AUDIO_STARTED, i0 = AudioCodec.AAC_LC.nativeValue)
        assertEquals(AudioMetadata("Intro", "", ""), audioOnly().metadata)
    }

    @Test
    fun `a cleared track and cover leave the audio screen without them`() {
        started()
        native.metadataValues = arrayOf("Song", "Artist", "")
        native.coverValue = byteArrayOf(1, 2, 3)
        send(EventType.AUDIO_STARTED, i0 = AudioCodec.ALAC.nativeValue)
        send(EventType.AUDIO_METADATA, i0 = 1, s0 = "Song", s1 = "Artist")
        send(EventType.COVER_ART, i0 = 3, i1 = 1)
        native.metadataValues = null
        send(EventType.AUDIO_METADATA, i0 = 2)
        send(EventType.COVER_ART, i0 = 0, i1 = 2)
        assertNull(audioOnly().metadata)
        assertNull(audioOnly().coverArt)
        assertEquals(1, native.coverCalls, "an image of size 0 is not read")
    }

    @Test
    fun `the event previews show until the full text is read`() {
        started()
        send(EventType.AUDIO_STARTED, i0 = AudioCodec.ALAC.nativeValue)
        native.listener!!.onEvent(EventType.AUDIO_METADATA.code, 3, 1, 0, "Preview", "Artist")
        // FakeNativeApi answers null (no track): the pull, run right after, wins over the preview.
        assertNull(audioOnly().metadata)
        assertEquals(1, native.metadataCalls)
    }

    @Test
    fun `audio that stops goes back to waiting, or shows connection lost when it was lost`() {
        started()
        send(EventType.AUDIO_STARTED, i0 = AudioCodec.ALAC.nativeValue)
        val seen = events { send(EventType.AUDIO_STOPPED, i0 = StopReason.MIRROR_STOPPED.code) }
        assertEquals(listOf<EngineEvent>(EngineEvent.AudioStopped(StopReason.MIRROR_STOPPED)), seen)
        assertIs<ReceiverState.Idle>(engine.state.value)

        send(EventType.AUDIO_STARTED, i0 = AudioCodec.ALAC.nativeValue)
        send(EventType.AUDIO_PROGRESS, i0 = 5_000, i1 = 60_000)
        send(EventType.AUDIO_STOPPED, i0 = StopReason.WATCHDOG.code)
        assertEquals(ReceiverState.ConnectionLost(phone, StopReason.WATCHDOG), engine.state.value)

        send(EventType.AUDIO_STARTED, i0 = AudioCodec.ALAC.nativeValue)
        assertNull(audioOnly().progress, "a new session starts without the old position")
    }

    @Test
    fun `audio beside mirroring keeps the mirror and adds the audio figures`() {
        native.videoStatsValues = longArrayOf(2, 2532, 1170, 1000, 990, 7, 5994, 12345, 16700)
        native.audioStatsValues = longArrayOf(3, 44_100, 2, 900, 4, -40, -2_500, 120_000, 1, 6, -1_200, 0)
        started()
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H265.nativeValue, i1 = (2532 shl 16) or 1170)
        val seen = events { send(EventType.AUDIO_STARTED, i0 = AudioCodec.AAC_ELD.nativeValue, i1 = 1) }
        assertEquals(listOf<EngineEvent>(EngineEvent.AudioStarted(AudioCodec.AAC_ELD, withVideo = true)), seen)
        assertIs<ReceiverState.Mirroring>(engine.state.value)
        thread.advance(0)
        val stats = engine.stats.value!!
        assertEquals(VideoCodec.H265, stats.video!!.codec)
        assertEquals(AudioStats("AAC-ELD", 44_100, 2, 4, -40, syncErrorMs = -2.5, underruns = 1, latencyMs = 120.0), stats.audio)
        send(EventType.AUDIO_STOPPED, i0 = StopReason.MIRROR_STOPPED.code)
        assertIs<ReceiverState.Mirroring>(engine.state.value, "audio that stops beside a mirror leaves the mirror")
    }

    @Test
    fun `audio only polls the audio figures, never the video ones`() {
        native.audioStatsValues = longArrayOf(1, 44_100, 2, 50, 0, 0, 300, 90_000, 0, 0, 0, 1)
        started()
        send(EventType.AUDIO_STARTED, i0 = AudioCodec.ALAC.nativeValue)
        thread.advance(0)
        assertEquals(AudioStats("ALAC", 44_100, 2, 0, 0, syncErrorMs = 0.3, underruns = 0, latencyMs = 90.0), engine.stats.value?.audio)
        assertNull(engine.stats.value?.video)
        assertEquals(0, native.videoStatsCalls)
        thread.advance(RealEngine.STATS_PERIOD_MS)
        assertEquals(2, native.audioStatsCalls)
        send(EventType.AUDIO_STOPPED, i0 = StopReason.MIRROR_STOPPED.code)
        assertNull(engine.stats.value)
        thread.advance(10_000)
        assertEquals(2, native.audioStatsCalls)
    }

    @Test
    fun `audio stats map every field and an unknown codec`() {
        assertNull(RealEngine.audioStatsOf(LongArray(0)))
        assertNull(RealEngine.audioStatsOf(LongArray(NativeConstants.AUDIO_STATS_COUNT - 1)))
        val unknown = RealEngine.audioStatsOf(longArrayOf(9, -1, -1, 0, Long.MAX_VALUE, Long.MAX_VALUE, 0, 0, 0, 0, 0, 0))!!
        assertEquals("audio", unknown.codec)
        assertEquals(0, unknown.sampleRate)
        assertEquals(Long.MAX_VALUE, unknown.packetsDropped)
        assertEquals(Int.MAX_VALUE, unknown.avOffsetMs)
        assertEquals("AAC-LC", RealEngine.audioCodecName(AudioCodec.AAC_LC))
    }

    @Test
    fun `a right code ends the PIN prompt, and the audio that follows shows`() {
        runTest { engine.start(config.copy(access = AccessMode.PIN)) }
        send(EventType.PIN_SHOWN, i0 = 1234, s0 = "Phone")
        // A right code: the native engine clears it (ac_pin_paired) before the client streams.
        send(EventType.PIN_CLEARED)
        send(EventType.AUDIO_STARTED, i0 = AudioCodec.ALAC.nativeValue)
        assertIs<ReceiverState.AudioOnly>(engine.state.value)
    }

    @Test
    fun `a newcomer's PIN stays up when the mirroring client sends a new picture size`() {
        runTest { engine.start(config.copy(access = AccessMode.PIN)) }
        send(EventType.CLIENT_CONNECTED, s0 = "Phone", s1 = "iPhone15,2")
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)
        send(EventType.PIN_SHOWN, i0 = 1234, s0 = "Pad")
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H264.nativeValue, i1 = (1280 shl 16) or 720)
        assertEquals("1234", assertIs<ReceiverState.PinShown>(engine.state.value).pin, "no code was entered")
    }

    @Test
    fun `a newcomer's right code ends its PIN, and its mirror on its own session shows`() {
        runTest { engine.start(config.copy(access = AccessMode.PIN)) }
        send(EventType.CLIENT_CONNECTED, s0 = "Phone", s1 = "iPhone15,2")
        send(EventType.AUDIO_STARTED, i0 = AudioCodec.ALAC.nativeValue)
        // The native engine sends a newcomer's code on the session it runs, the streaming one (emit_pin_step).
        send(EventType.PIN_SHOWN, i0 = 1234, s0 = "Pad")
        // A right code: the native engine clears it (ac_pin_paired) before the newcomer streams.
        send(EventType.PIN_CLEARED)
        send(EventType.VIDEO_CONFIGURED, session = 5, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)
        assertIs<ReceiverState.Mirroring>(engine.state.value, "the newcomer's code was right")
    }
}
