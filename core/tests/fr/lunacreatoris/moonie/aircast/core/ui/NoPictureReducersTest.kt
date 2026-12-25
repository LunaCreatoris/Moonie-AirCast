package fr.lunacreatoris.moonie.aircast.core.ui

import fr.lunacreatoris.moonie.aircast.core.AudioMetadata
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.StreamStats
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.VideoStats
import fr.lunacreatoris.moonie.aircast.core.ui.NoPictureReducers.NO_PICTURE_AFTER_MS
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

class NoPictureReducersTest {
    private val clock = ManualClock()
    private val mac = ClientInfo("MacBook Pro", "Mac15,7", null)
    private val idle = ReceiverState.Idle("Den", "192.0.2.20")
    private val mirroring = ReceiverState.Mirroring(mac, VideoCodec.H264, 1920, 1080)

    private fun now() = clock.nowMonotonicMs()

    private fun stats(fps: Double) =
        StreamStats(VideoStats(VideoCodec.H264, 1920, 1080, fps, 0, 0, 0.0), audio = null)

    private fun NoPictureWatch.event(event: EngineEvent) = NoPictureReducers.onEvent(this, event, now())

    private fun NoPictureWatch.state(state: ReceiverState) = NoPictureReducers.onState(this, state, now())

    private fun NoPictureWatch.card(state: ReceiverState) = NoPictureReducers.card(this, state, now())

    /** A session whose stream is configured: the client was admitted, then its mirroring started. */
    private fun streaming() = NoPictureWatch().event(EngineEvent.ClientConnected(mac)).state(mirroring)

    @Test
    fun `nothing shows while the receiver is idle with no session`() {
        val watch = NoPictureWatch().state(idle)
        clock.advanceMs(60_000)
        assertFalse(watch.open)
        assertNull(watch.card(idle))
    }

    @Test
    fun `the card comes once a mirroring session waited the delay without a frame`() {
        val watch = streaming()
        clock.advanceMs(NO_PICTURE_AFTER_MS - 1)
        assertNull(watch.card(mirroring))
        clock.advanceMs(1)
        assertEquals(NoPictureUiState("MacBook Pro"), watch.card(mirroring))
    }

    @Test
    fun `an admitted client that never configures its stream gets the card over Home`() {
        val watch = NoPictureWatch().event(EngineEvent.ClientConnected(mac)).state(idle)
        clock.advanceMs(NO_PICTURE_AFTER_MS)
        assertEquals(NoPictureUiState("MacBook Pro"), watch.card(idle))
    }

    @Test
    fun `a stream seen without its connection starts the wait when it shows`() {
        clock.advanceMs(30_000)
        val watch = NoPictureWatch().state(mirroring)
        assertTrue(watch.streaming)
        clock.advanceMs(NO_PICTURE_AFTER_MS - 1)
        assertNull(watch.card(mirroring))
        clock.advanceMs(1)
        assertEquals(NoPictureUiState("MacBook Pro"), watch.card(mirroring))
    }

    @Test
    fun `the first measured frame hides the card for the rest of the session`() {
        var watch = streaming()
        clock.advanceMs(NO_PICTURE_AFTER_MS)
        watch = NoPictureReducers.onStats(watch, stats(0.0))
        assertEquals(NoPictureUiState("MacBook Pro"), watch.card(mirroring), "a zero frame rate proves nothing")
        watch = NoPictureReducers.onStats(watch, StreamStats(video = null, audio = null))
        assertEquals(NoPictureUiState("MacBook Pro"), watch.card(mirroring), "no video figures prove nothing")
        watch = NoPictureReducers.onStats(watch, stats(0.5))
        assertNull(watch.card(mirroring))
        // A still screen sends no frames after the first one: the card stays hidden.
        watch = NoPictureReducers.onStats(watch, stats(0.0))
        clock.advanceMs(60_000)
        assertNull(watch.card(mirroring))
    }

    @Test
    fun `a frame seen early means the card never shows`() {
        val watch = NoPictureReducers.onStats(streaming(), stats(59.9))
        clock.advanceMs(NO_PICTURE_AFTER_MS * 10)
        assertNull(watch.card(mirroring))
    }

    @Test
    fun `stats outside a session change nothing`() {
        assertEquals(NoPictureWatch(), NoPictureReducers.onStats(NoPictureWatch(), stats(30.0)))
    }

    @Test
    fun `no card shows during a prompt, and the wait starts again once it ends`() {
        // PIN pairing: the client is admitted, then types the code for longer than the delay.
        var watch = NoPictureWatch().event(EngineEvent.ClientConnected(mac))
        watch = watch.state(ReceiverState.PinShown("0427", mac, 60, 0))
        clock.advanceMs(NO_PICTURE_AFTER_MS * 3)
        assertNull(watch.card(ReceiverState.PinShown("0427", mac, 40, 0)))
        assertNull(watch.card(idle), "the prompt holds the card even if the state read is not a prompt")
        watch = watch.state(idle)
        assertNull(watch.card(idle), "the code was right: the stream gets its own wait")
        clock.advanceMs(NO_PICTURE_AFTER_MS)
        assertEquals(NoPictureUiState("MacBook Pro"), watch.card(idle))
    }

    @Test
    fun `ask and braked prompts hold the card too`() {
        for (prompt in listOf(ReceiverState.AskPending(1, mac), ReceiverState.PinBraked(mac, null))) {
            var watch = streaming().state(prompt)
            clock.advanceMs(NO_PICTURE_AFTER_MS)
            assertNull(watch.card(prompt))
            watch = watch.state(mirroring)
            clock.advanceMs(NO_PICTURE_AFTER_MS - 1)
            assertNull(watch.card(mirroring))
            clock.advanceMs(1)
            assertEquals(NoPictureUiState("MacBook Pro"), watch.card(mirroring))
        }
    }

    @Test
    fun `dismissing keeps the card closed for the session, a new client starts afresh`() {
        var watch = streaming()
        clock.advanceMs(NO_PICTURE_AFTER_MS)
        watch = NoPictureReducers.dismiss(watch)
        clock.advanceMs(60_000)
        assertNull(watch.card(mirroring))
        watch = watch.event(EngineEvent.ClientConnected(ClientInfo("iPad", "", null)))
        assertFalse(watch.dismissed)
        clock.advanceMs(NO_PICTURE_AFTER_MS)
        assertEquals(NoPictureUiState("iPad"), watch.card(idle))
    }

    @Test
    fun `dismissing with no session does nothing`() {
        assertEquals(NoPictureWatch(), NoPictureReducers.dismiss(NoPictureWatch()))
    }

    @Test
    fun `a stopped stream or a closed connection ends the wait`() {
        for (event in listOf(EngineEvent.VideoStopped(StopReason.ENGINE_STOPPED), EngineEvent.ConnectionClosed(3))) {
            val watch = streaming().event(event)
            clock.advanceMs(NO_PICTURE_AFTER_MS)
            assertFalse(watch.open, "$event")
            assertNull(watch.card(idle), "$event")
            assertNull(watch.card(mirroring), "$event")
        }
    }

    @Test
    fun `Home after a stream ends the session, Home before one keeps it`() {
        assertFalse(streaming().state(idle).open)
        assertTrue(NoPictureWatch().event(EngineEvent.ClientConnected(mac)).state(idle).open)
    }

    @Test
    fun `loss, error and audio end the wait and show no card`() {
        val others =
            listOf(
                ReceiverState.ConnectionLost(mac, StopReason.WATCHDOG),
                ReceiverState.Error(-2),
                ReceiverState.AudioOnly(mac, AudioMetadata("Song", "Band", "Album"), null),
            )
        for (other in others) {
            val opened = streaming()
            clock.advanceMs(NO_PICTURE_AFTER_MS)
            assertNull(opened.card(other), "no card over $other")
            assertFalse(opened.state(other).open, "$other ends the session's wait")
        }
    }

    @Test
    fun `no card over audio, even with a session still armed`() {
        val audio =
            listOf(
                ReceiverState.AudioOnly(mac, null, null),
                ReceiverState.AudioOnly(mac, AudioMetadata("Song", "Band", "Album"), null, AudioProgress(84_000, 221_000)),
                ReceiverState.AudioOnly(mac, null, null, AudioProgress(84_000, 221_000), paused = true),
            )
        for (other in audio) {
            // The watch has not seen the new state yet: the card still never draws over it.
            val armed = streaming()
            clock.advanceMs(NO_PICTURE_AFTER_MS)
            assertTrue(armed.armed)
            assertNull(armed.card(other), "no card over $other while armed")
            // Once seen, the session's wait is over, and coming back to Home shows nothing either.
            val seen = armed.state(other)
            assertFalse(seen.open, "$other ends the wait")
            clock.advanceMs(NO_PICTURE_AFTER_MS)
            assertNull(seen.card(other))
            assertNull(seen.state(idle).card(idle))
        }
    }

    @Test
    fun `events that say nothing about the session change nothing`() {
        val watch = streaming()
        assertEquals(watch, watch.event(EngineEvent.VideoStarted))
        assertEquals(watch, watch.event(EngineEvent.Started(7000)))
    }

    @Test
    fun `the client name falls back to the stream's when the connection gave none`() {
        val watch = NoPictureWatch().event(EngineEvent.ClientConnected(ClientInfo("", "", null))).state(mirroring)
        clock.advanceMs(NO_PICTURE_AFTER_MS)
        assertEquals(NoPictureUiState("MacBook Pro"), watch.card(mirroring))
    }

    @Test
    fun `a connection event read after its stream's state keeps the session's wait`() {
        val watch = NoPictureWatch().state(mirroring)
        clock.advanceMs(1_000)
        val late = watch.event(EngineEvent.ClientConnected(mac))
        assertEquals(watch, late)
        assertFalse(late.state(idle).open, "the stream's end still ends the session")
    }

    @Test
    fun `another client taking over starts a fresh wait`() {
        var watch = NoPictureReducers.onStats(streaming(), stats(60.0))
        clock.advanceMs(1_000)
        watch = watch.event(EngineEvent.ClientConnected(ClientInfo("iPad", "", null)))
        assertFalse(watch.pictureSeen)
        assertFalse(watch.streaming)
        clock.advanceMs(NO_PICTURE_AFTER_MS)
        assertEquals(NoPictureUiState("iPad"), watch.card(idle))
    }

    @Test
    fun `the card shows the client's name cleaned of line breaks and controls`() {
        val hostile = mac.copy(name = "\n".repeat(127))
        val watch = NoPictureWatch().event(EngineEvent.ClientConnected(hostile)).state(idle)
        clock.advanceMs(NO_PICTURE_AFTER_MS)
        assertEquals(NoPictureUiState(""), watch.card(idle))
    }
}
