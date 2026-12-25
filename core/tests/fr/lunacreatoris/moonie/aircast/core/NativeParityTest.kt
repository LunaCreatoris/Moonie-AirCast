package fr.lunacreatoris.moonie.aircast.core

import java.io.File
import kotlin.test.Test
import kotlin.test.assertEquals

/** The Kotlin enums carry the same numbers as the frozen C headers in native/include/aircast. */
class NativeParityTest {
    private val include = File(requireNotNull(System.getProperty("aircast.nativeInclude")) { "aircast.nativeInclude unset" })
    private val headers = File(include, "events.h").readText() + File(include, "aircast.h").readText()

    /** Every `PREFIX_NAME = value` in the headers, as NAME to value, in order. */
    private fun constants(prefix: String): List<Pair<String, Int>> =
        Regex("""\b${prefix}_([A-Z0-9_]+)\s*=\s*(\d+)""")
            .findAll(headers)
            .map { it.groupValues[1] to it.groupValues[2].toInt() }
            .toList()

    @Test
    fun `event types match events_h`() {
        val native = constants("AC_EV")
        assertEquals(native, EventType.entries.map { it.name to it.code })
        assertEquals(native.size, native.map { it.second }.toSet().size, "event numbers are unique")
    }

    @Test
    fun `reject and stop reasons match events_h`() {
        assertEquals(constants("AC_REJECT"), RejectReason.entries.map { it.name to it.code })
        assertEquals(constants("AC_STOP"), StopReason.entries.map { it.name to it.code })
    }

    @Test
    fun `access modes and codecs match aircast_h`() {
        assertEquals(constants("AC_ACCESS"), AccessMode.entries.map { it.name to it.nativeValue })
        assertEquals(constants("AC_CODEC"), VideoCodec.entries.map { it.name to it.nativeValue })
    }

    @Test
    fun `audio codecs match the headers`() {
        assertEquals(constants("AC_AUDIO"), AudioCodec.entries.map { it.name to it.nativeValue })
        assertEquals(AudioCodec.AAC_ELD, AudioCodec.fromNative(3))
        assertEquals(null, AudioCodec.fromNative(0))
    }

    @Test
    fun `capability bits match aircast_h`() {
        val native = Regex("""#define AC_CAP_([A-Z_]+) \(1u << (\d+)\)""")
            .findAll(headers)
            .map { it.groupValues[1] to (1 shl it.groupValues[2].toInt()) }
            .toList()
        assertEquals(native, Capability.entries.map { it.name to it.bit })
    }

    @Test
    fun `capabilities decode from a native bitmask`() {
        assertEquals(setOf(Capability.ASK, Capability.NERD_VIDEO), Capability.fromBits((1 shl 0) or (1 shl 7) or (1 shl 30)))
        assertEquals(Capability.entries.toSet(), Capability.fromBits(-1))
    }

    @Test
    fun `unknown native codes decode to null`() {
        assertEquals(null, EventType.fromCode(0))
        assertEquals(EventType.COVER_ART, EventType.fromCode(16))
        assertEquals(EventType.AUDIO_PAUSED, EventType.fromCode(20))
        assertEquals(null, EventType.fromCode(21))
        assertEquals(StopReason.AUDIO_DECODER, StopReason.fromCode(9))
        assertEquals(null, StopReason.fromCode(10))
        assertEquals(null, StopReason.fromCode(99))
        assertEquals(RejectReason.WRONG_PIN, RejectReason.fromCode(1))
    }
}
