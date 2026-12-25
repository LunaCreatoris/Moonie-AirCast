package fr.lunacreatoris.moonie.aircast.diagnostics

import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.RejectReason
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.ui.DecoderInfo
import fr.lunacreatoris.moonie.aircast.core.ui.DecoderKind
import fr.lunacreatoris.moonie.aircast.core.ui.LogLevel
import fr.lunacreatoris.moonie.aircast.core.ui.NetworkLink
import org.junit.Test
import java.util.TimeZone
import kotlin.test.assertEquals
import kotlin.test.assertNull

/** The log ring, the engine's log lines and the platform facts behind the Diagnostics screen. */
class DiagnosticsSourcesTest {
    private val client = ClientInfo("MacBook Pro", "Mac15,3", null)

    @Test
    fun `names and messages from the network are escaped, so one event stays one honest line`() {
        val hostile = ClientInfo("Mac\r\nerror\u202E", "Mac15,3", null)
        assertEquals(
            LogLevel.Info to "client: Mac\\u{000D}\\u{000A}error\\u{202E} connected",
            EngineLog.describe(EngineEvent.ClientConnected(hostile)),
        )
        assertEquals("error -3: bad\\u{0000}", EngineLog.describe(EngineEvent.Failure(-3, "bad\u0000")).second)
        assertEquals(
            "mdns: announced _airplay._tcp as \"A\\u{2066}B\"",
            EngineLog.describe(EngineEvent.MdnsRegistered("_airplay._tcp", "A\u2066B")).second,
        )
        val asking = ReceiverState.AskPending(1, hostile.copy(name = "Mac\nx"), 30_000)
        assertEquals("ask: Mac\\u{000A}x asks to connect", EngineLog.describe(asking)?.second)
    }

    @Test
    fun `the ring keeps the newest lines, oldest first, dated in local time`() {
        // ManualClock starts at 2026-01-01T00:00:00Z; one hour east of UTC gives 01:00:00.
        val clock = ManualClock()
        val ring = LogRing(clock, { TimeZone.getTimeZone("GMT+01:00") }, capacity = 2)
        ring.add(LogLevel.Info, "one")
        clock.advanceSeconds(61)
        ring.add(LogLevel.Warning, "two")
        ring.add(LogLevel.Error, "three")
        assertEquals(listOf("two", "three"), ring.lines.value.map { it.message })
        assertEquals(
            "01:01:01",
            ring.lines.value
                .first()
                .clock,
        )
        assertEquals(
            LogLevel.Error,
            ring.lines.value
                .last()
                .level,
        )
    }

    @Test
    fun `a time before the epoch day still gives a time of day`() {
        val ring = LogRing({ 0L }, { TimeZone.getTimeZone("GMT-05:00") })
        ring.add(LogLevel.Info, "x")
        assertEquals(
            "19:00:00",
            ring.lines.value
                .single()
                .clock,
        )
    }

    @Test
    fun `engine events and states become short log lines`() {
        assertEquals(LogLevel.Info to "pair: MacBook Pro paired", EngineLog.describe(EngineEvent.ClientPaired(client)))
        assertEquals(
            LogLevel.Warning to "pair: MacBook Pro refused (wrong pin)",
            EngineLog.describe(EngineEvent.ClientRejected(client, RejectReason.WRONG_PIN)),
        )
        assertEquals(
            LogLevel.Info to "video: stopped (watchdog), surface cleared",
            EngineLog.describe(EngineEvent.VideoStopped(StopReason.WATCHDOG)),
        )
        assertEquals(LogLevel.Error, EngineLog.describe(EngineEvent.Failure(-3, "network")).first)
        assertEquals(
            LogLevel.Info to "video: H.265 3840x2160",
            EngineLog.describe(ReceiverState.Mirroring(client, VideoCodec.H265, 3840, 2160)),
        )
        assertEquals(LogLevel.Warning, EngineLog.describe(ReceiverState.PinBraked(client, null))?.first)
        assertEquals(LogLevel.Warning, EngineLog.describe(ReceiverState.PinShown("1234", client, 60, 1))?.first)
        assertNull(EngineLog.describe(ReceiverState.Idle("Den", null)))
    }

    @Test
    fun `one decoder chip per format, hardware when any decoder of it is`() {
        val chips =
            PlatformInfo.decoders(
                listOf(
                    CodecEntry("video/avc", hardware = false),
                    CodecEntry("video/avc", hardware = true),
                    CodecEntry("VIDEO/HEVC", hardware = false),
                    CodecEntry("audio/mp4a-latm", hardware = false),
                    CodecEntry("video/vp9", hardware = true),
                ),
            )
        assertEquals(
            listOf(
                DecoderInfo("H.264", DecoderKind.Hardware, video = true),
                DecoderInfo("H.265", DecoderKind.Software, video = true),
                DecoderInfo("AAC", DecoderKind.Software, video = false),
            ),
            chips,
        )
        assertEquals(emptyList(), PlatformInfo.decoders(emptyList()))
    }

    @Test
    fun `Ethernet wins over Wi-Fi, and no transport is no link`() {
        assertEquals(NetworkLink.Ethernet, PlatformInfo.link(ethernet = true, wifi = true))
        assertEquals(NetworkLink.WiFi, PlatformInfo.link(ethernet = false, wifi = true))
        assertNull(PlatformInfo.link(ethernet = false, wifi = false))
    }
}
