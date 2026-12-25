package fr.lunacreatoris.moonie.aircast.core.ui

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

class StreamReducersTest {
    private val app = AppInfo("0.1.0", "arm64-v8a")
    private val mirroring = StreamUiState.Mirroring(MirroringUiState("MacBook Pro", VideoCodec.H264, 1920, 1080, null))
    private val audio = StreamUiState.Audio(AudioUiState("iPhone", "Song", "Band", "Album", null))
    private val home = StreamUiState.Home(HomeUiState("Den", null, AccessMode.PIN, HomeStatus.Ready, app))

    @Test
    fun `losses are the stops the client did not ask for`() {
        val losses = StopReason.entries.filter(StreamReducers::isLoss).toSet()
        assertEquals(
            setOf(StopReason.VIDEO_RESET, StopReason.CONN_DESTROY, StopReason.CONN_RESET, StopReason.WATCHDOG),
            losses,
        )
    }

    @Test
    fun `a lost stream shows connection lost for the client that streamed`() {
        assertEquals(
            StreamUiState.Lost(LostUiState("MacBook Pro", StopReason.WATCHDOG)),
            StreamReducers.onVideoStopped(mirroring, StopReason.WATCHDOG),
        )
        assertEquals(
            StreamUiState.Lost(LostUiState("iPhone", StopReason.CONN_RESET)),
            StreamReducers.onVideoStopped(audio, StopReason.CONN_RESET),
        )
    }

    @Test
    fun `a stop on purpose or outside a stream keeps following the engine`() {
        assertNull(StreamReducers.onVideoStopped(mirroring, StopReason.MIRROR_STOPPED))
        assertNull(StreamReducers.onVideoStopped(mirroring, StopReason.LOCAL_DISCONNECT))
        assertNull(StreamReducers.onVideoStopped(mirroring, StopReason.ENGINE_STOPPED))
        assertNull(StreamReducers.onVideoStopped(mirroring, StopReason.TAKEOVER))
        assertNull(StreamReducers.onVideoStopped(home, StopReason.WATCHDOG))
    }

    @Test
    fun `a countdown rounds up, ends at zero and never goes below`() {
        val clock = ManualClock()
        val countdown = StreamReducers.lostCountdown(clock.nowMonotonicMs())
        assertEquals(5, countdown.secondsLeft(clock.nowMonotonicMs()))
        clock.advanceMs(1)
        assertEquals(5, countdown.secondsLeft(clock.nowMonotonicMs()))
        clock.advanceMs(999)
        assertEquals(4, countdown.secondsLeft(clock.nowMonotonicMs()))
        clock.advanceMs(3_999)
        assertEquals(1, countdown.secondsLeft(clock.nowMonotonicMs()))
        assertFalse(countdown.expired(clock.nowMonotonicMs()))
        clock.advanceMs(1)
        assertTrue(countdown.expired(clock.nowMonotonicMs()))
        clock.advanceSeconds(60)
        assertEquals(0, countdown.secondsLeft(clock.nowMonotonicMs()))
    }

    @Test
    fun `a clock behind the start never shows more than the total`() {
        val countdown = StreamReducers.askCountdown(10_000)
        assertEquals(StreamReducers.ASK_TIMEOUT_S, countdown.secondsLeft(0))
        assertEquals(30, countdown.secondsLeft(10_000))
    }

    @Test
    fun `the ask wait matches the native core`() {
        // native/src/core/ac_internal.h: AC_ASK_TIMEOUT_MS 30000u
        assertEquals(30, StreamReducers.ASK_TIMEOUT_S)
    }

    @Test
    fun `progress is a share of the track, safe on unknown lengths`() {
        assertEquals(0.5f, AudioProgress(60_000, 120_000).fraction)
        assertEquals(1f, AudioProgress(200_000, 120_000).fraction)
        assertEquals(0f, AudioProgress(-5, 120_000).fraction)
        assertEquals(0f, AudioProgress(10_000, 0).fraction)
    }

    @Test
    fun `the braked overlay names the receiver`() {
        assertEquals(PinBrakedUiState("Den"), StreamReducers.pinBraked(ReceiverSettings(customName = "Den")))
        assertEquals(PinBrakedUiState("SHIELD"), StreamReducers.pinBraked(ReceiverSettings(), "SHIELD"))
    }
}
