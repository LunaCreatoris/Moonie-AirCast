package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import org.junit.Test
import kotlin.test.assertTrue

/** Breaker tests: the name the engine announces, from TV names the user never typed in Rename. */
class BreakConfigNameTest {
    private val id = DeviceId("02:00:00:00:00:01")

    private fun announced(tvName: String) = ConfigFactory.from(ReceiverSettings(), id, 0, 0, tvName).name

    @Test
    fun `break a TV name over 63 UTF-8 bytes is cut to one DNS label`() {
        // Expected: the announced name always fits NAME_MAX_BYTES, cut on a character boundary.
        listOf("x".repeat(100), "\u00E9".repeat(40), "\uD83D\uDCFA".repeat(20), "\u05D0".repeat(33)).forEach { tv ->
            val name = announced(tv)
            val bytes = name.toByteArray(Charsets.UTF_8)
            assertTrue(bytes.size <= ReceiverSettings.NAME_MAX_BYTES, "${bytes.size} bytes for a TV called ${tv.take(8)}...")
            assertTrue(String(bytes, Charsets.UTF_8) == name && name.isNotEmpty(), "cut inside a character")
        }
    }

    @Test
    fun `break a TV name holding a NUL character announces a usable name`() {
        // Expected: NUL ends the C string in native code, so the announced name never holds one.
        listOf("\u0000", "\u0000Living room", "Living\u0000room").forEach { tv ->
            val name = announced(tv)
            assertTrue('\u0000' !in name && name.isNotBlank(), "TV name ${tv.length} chars gives a name with NUL")
        }
    }
}
