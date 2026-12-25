package fr.lunacreatoris.moonie.aircast.nativebridge

import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.engine.RealEngine
import fr.lunacreatoris.moonie.aircast.testing.repoFile
import org.junit.Test
import java.lang.reflect.Method
import java.lang.reflect.Modifier
import kotlin.test.assertEquals
import kotlin.test.assertTrue

/** The Kotlin side of the JNI bridge matches native/src/android/jni_bridge.c and the frozen headers. */
class NativeContractTest {
    private val bridge = repoFile("native/src/android/jni_bridge.c").readText()
    private val aircastH = repoFile("native/include/aircast/aircast.h").readText()
    private val eventsH = repoFile("native/include/aircast/events.h").readText()

    private fun descriptor(type: Class<*>): String =
        when {
            type == Void.TYPE -> "V"
            type == Integer.TYPE -> "I"
            type == java.lang.Long.TYPE -> "J"
            type == java.lang.Boolean.TYPE -> "Z"
            type == java.lang.Byte.TYPE -> "B"
            type == java.lang.Float.TYPE -> "F"
            type.isArray -> "[" + descriptor(type.componentType!!)
            else -> "L" + type.name.replace('.', '/') + ";"
        }

    private fun descriptor(m: Method): String = m.parameterTypes.joinToString("", "(", ")") { descriptor(it) } + descriptor(m.returnType)

    /** The audio natives and listener methods, with the contract's exact descriptors. */
    private val audioNatives =
        mapOf(
            "nativeAudioMetadata" to "(J)[Ljava/lang/String;",
            "nativeCoverArt" to "(J)[B",
            "nativeAudioStats" to "(J)[J",
        )

    @Test
    fun `every native of AircastNative is registered by JNI_OnLoad with the same signature`() {
        val registered =
            Regex("""\{"(native\w+)", "([^"]+)"""").findAll(bridge).associate { it.groupValues[1] to it.groupValues[2] }
        val natives =
            AircastNative::class.java.declaredMethods
                .filter { Modifier.isNative(it.modifiers) }
                .associate { it.name to descriptor(it) }
        assertEquals(registered.toSortedMap(), natives.toSortedMap())
        audioNatives.forEach { (name, signature) ->
            assertEquals(signature, natives[name], "$name is declared with the contract's descriptor")
            assertEquals(signature, registered[name], "$name is registered with the contract's descriptor")
        }
        AircastNative::class.java.declaredMethods.filter { Modifier.isNative(it.modifiers) }.forEach {
            assertTrue(Modifier.isStatic(it.modifiers), "${it.name} must be static (@JvmStatic)")
        }
    }

    @Test
    fun `the stats and diagnostics natives are registered with their descriptors`() {
        assertTrue(bridge.contains("""{"nativeVideoStats", "(J)[J", (void *)native_video_stats}"""))
        assertTrue(bridge.contains("""{"nativeDroppedEvents", "(J)J", (void *)native_dropped_events}"""))
        val natives =
            AircastNative::class.java.declaredMethods
                .filter { Modifier.isNative(it.modifiers) }
                .associateBy { it.name }
        assertEquals("(J)[J", descriptor(natives.getValue("nativeVideoStats")))
        assertEquals("(J)J", descriptor(natives.getValue("nativeDroppedEvents")))
    }

    @Test
    fun `the PIN cancel native is registered with its descriptor and calls ac_pin_cancel`() {
        assertTrue(bridge.contains("""{"nativePinCancel", "(J)I", (void *)native_pin_cancel}"""))
        assertTrue(bridge.contains("ac_pin_cancel(b->engine)"))
        assertTrue(aircastH.contains("int ac_pin_cancel(ac_engine *engine);"))
        val natives =
            AircastNative::class.java.declaredMethods
                .filter { Modifier.isNative(it.modifiers) }
                .associateBy { it.name }
        assertEquals("(J)I", descriptor(natives.getValue("nativePinCancel")))
    }

    @Test
    fun `the video stats layout matches the bridge`() {
        assertEquals(NativeConstants.VIDEO_STATS_COUNT, define(bridge, "VIDEO_STATS_COUNT").toInt())
        // The bridge fills the array in ac_video_stats order; the Kotlin indices follow the same order.
        val fields =
            Regex("""clamp_u64\(stats\.(\w+)\)|\(jlong\)stats\.(\w+)""")
                .findAll(bridge)
                .map { m -> m.groupValues[1].ifEmpty { m.groupValues[2] } }
                .toList()
        assertEquals(
            listOf(
                "codec",
                "width",
                "height",
                "frames_in",
                "frames_out",
                "frames_dropped",
                "fps_x100",
                "bitrate_kbps",
                "decode_latency_us",
            ),
            fields,
        )
        val indices =
            with(NativeConstants) {
                listOf(
                    STAT_CODEC,
                    STAT_WIDTH,
                    STAT_HEIGHT,
                    STAT_FRAMES_IN,
                    STAT_FRAMES_OUT,
                    STAT_FRAMES_DROPPED,
                    STAT_FPS_X100,
                    STAT_BITRATE_KBPS,
                    STAT_DECODE_LATENCY_US,
                )
            }
        assertEquals((0 until NativeConstants.VIDEO_STATS_COUNT).toList(), indices)
    }

    @Test
    fun `the audio array layouts follow ac_audio_stats`() {
        // nativeAudioStats fills its array in ac_audio_stats field order; the indices follow the same order.
        val struct = Regex("""typedef struct ac_audio_stats \{(.*?)\} ac_audio_stats;""", RegexOption.DOT_MATCHES_ALL).find(aircastH)!!
        val fields =
            Regex("""^\s*\w+ (\w+);""", RegexOption.MULTILINE)
                .findAll(struct.groupValues[1])
                .map { it.groupValues[1] }
                .filter { it != "size" }
                .toList()
        assertEquals(NativeConstants.AUDIO_STATS_COUNT, fields.size)
        val indices =
            with(NativeConstants) {
                mapOf(
                    "codec" to AUDIO_STAT_CODEC,
                    "sample_rate" to AUDIO_STAT_SAMPLE_RATE,
                    "channels" to AUDIO_STAT_CHANNELS,
                    "packets_in" to AUDIO_STAT_PACKETS_IN,
                    "packets_dropped" to AUDIO_STAT_PACKETS_DROPPED,
                    "av_offset_ms" to AUDIO_STAT_AV_OFFSET_MS,
                    "sync_error_us" to AUDIO_STAT_SYNC_ERROR_US,
                    "latency_us" to AUDIO_STAT_LATENCY_US,
                    "underruns" to AUDIO_STAT_UNDERRUNS,
                    "corrections" to AUDIO_STAT_CORRECTIONS,
                    "volume_db_x100" to AUDIO_STAT_VOLUME_DB_X100,
                    "muted" to AUDIO_STAT_MUTED,
                )
            }
        assertEquals(fields, indices.entries.sortedBy { it.value }.map { it.key })
        assertEquals((0 until NativeConstants.AUDIO_STATS_COUNT).toList(), indices.values.sorted())
        assertEquals(listOf(0, 1, 2), with(NativeConstants) { listOf(METADATA_TITLE, METADATA_ARTIST, METADATA_ALBUM) })
        assertEquals(3, NativeConstants.METADATA_COUNT)
        assertEquals(NativeConstants.METADATA_COUNT, define(bridge, "METADATA_COUNT").toInt())
        assertEquals(NativeConstants.AUDIO_STATS_COUNT, define(bridge, "AUDIO_STATS_COUNT").toInt())
        // The bridge fills nativeAudioStats' array from its ac_audio_stats (named audio) in that same order.
        val filled =
            Regex("""clamp_u64\(audio\.(\w+)\)|\(jlong\)\(?audio\.(\w+)""")
                .findAll(bridge)
                .map { m -> m.groupValues[1].ifEmpty { m.groupValues[2] } }
                .toList()
        assertEquals(fields, filled)
    }

    @Test
    fun `the JNI class name is the Kotlin class`() {
        val name = Regex("""#define CLASS_NAME "([^"]+)"""").find(bridge)!!.groupValues[1]
        assertEquals(AircastNative::class.java.name.replace('.', '/'), name)
    }

    @Test
    fun `the listener methods match what the bridge looks up`() {
        val lookups =
            Regex("""GetMethodID\(env, lc, "(\w+)", "([^"]+)"\)""").findAll(bridge).associate { it.groupValues[1] to it.groupValues[2] }
        val methods = NativeListener::class.java.declaredMethods.associate { it.name to descriptor(it) }
        assertEquals(lookups.toSortedMap(), methods.toSortedMap())
    }

    private fun define(
        source: String,
        name: String,
    ): String = Regex("""#define $name \(?([^)\s]+)\)?""").find(source)?.groupValues?.get(1) ?: error("$name not found")

    @Test
    fun `constants match aircast_h, events_h and jni_bridge_c`() {
        assertEquals(NativeConstants.AC_OK, define(aircastH, "AC_OK").toInt())
        assertEquals(NativeConstants.AC_ERR_INVALID, define(aircastH, "AC_ERR_INVALID").toInt())
        assertEquals(NativeConstants.AC_ERR_STATE, define(aircastH, "AC_ERR_STATE").toInt())
        assertEquals(NativeConstants.AC_ERR_NOMEM, define(aircastH, "AC_ERR_NOMEM").toInt())
        assertEquals(NativeConstants.AC_ERR_UNSUPPORTED, define(aircastH, "AC_ERR_UNSUPPORTED").toInt())
        assertEquals(NativeConstants.AC_SESSION_NONE, define(eventsH, "AC_SESSION_NONE").toInt())
        assertTrue(bridge.contains("#define FLAG_H265 (1 << 0)"))
        assertEquals(1 shl 0, NativeConstants.FLAG_H265)
        assertTrue(bridge.contains("#define FLAG_TAKEOVER (1 << 1)"))
        assertEquals(1 shl 1, NativeConstants.FLAG_TAKEOVER)
        assertEquals(NativeConstants.FLAG_LOG_SHIFT, define(bridge, "FLAG_LOG_SHIFT").toInt())
        assertEquals(RealEngine.DEFAULT_PAIR_DAYS, define(bridge, "DEFAULT_PAIR_EXPIRY_DAYS").toInt())
        assertTrue(aircastH.contains("AC_LOG_INFO = ${NativeConstants.LOG_INFO}"))
    }

    @Test
    fun `the PIN lifetime matches the native core`() {
        val pinH = repoFile("native/src/core/ac_pin.h").readText()
        assertEquals(RealEngine.PIN_LIFETIME_S * 1000, define(pinH, "AC_PIN_LIFETIME_MS").toInt())
    }

    @Test
    fun `every event type of events_h is known to the Kotlin side`() {
        val codes = Regex("""\bAC_EV_[A-Z0-9_]+\s*=\s*(\d+)""").findAll(eventsH).map { it.groupValues[1].toInt() }.toList()
        assertTrue(codes.isNotEmpty())
        codes.forEach { assertTrue(EventType.fromCode(it) != null, "event $it unknown") }
    }

    @Test
    fun `flags pack H265, takeover and the log level`() {
        assertEquals(0x21, NativeConstants.flags(hevc = true, takeover = false))
        assertEquals(0x22, NativeConstants.flags(hevc = false, takeover = true))
        assertEquals(0x33, NativeConstants.flags(hevc = true, takeover = true, logLevel = 3))
    }

    @Test
    fun `the ABI is the last field of the version string`() {
        assertEquals("arm64-v8a", abiOfNativeVersion("aircast 0.1.0; UxPlay v1.73.7; OpenSSL 3.5.10; libplist 2.8.1; arm64-v8a"))
        assertEquals(null, abiOfNativeVersion("aircast 0.1.0"))
        assertEquals(null, abiOfNativeVersion(null))
    }
}
