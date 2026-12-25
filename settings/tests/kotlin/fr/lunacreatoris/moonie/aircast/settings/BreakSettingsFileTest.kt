package fr.lunacreatoris.moonie.aircast.settings

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNull

/** Breaker tests: settings files the reader must survive field by field. */
class BreakSettingsFileTest {
    private fun decode(text: String) = ReceiverSettingsSerializer.decode(text.toByteArray(Charsets.UTF_8))

    @Test
    fun `break a stored name over the 63-byte label limit is not used`() {
        // Expected: a stored name the rename screen would refuse falls back to the TV's own name (null).
        assertNull(decode("customName=${"x".repeat(200)}\n").customName)
        assertNull(decode("customName=${"\u00E9".repeat(40)}\n").customName, "40 characters but 80 bytes")
    }

    @Test
    fun `break a stored name holding a NUL character is not used`() {
        // Expected: NUL would cut the announced name in native code; such a stored name follows the TV instead.
        assertNull(decode("customName=Den\u0000\n").customName)
    }

    @Test
    fun `break one line without a key does not reset every other setting`() {
        // Expected: reading is forgiving field by field, so one bad line drops that line only.
        val settings = decode("access=ASK\nnerd=true\ngarbage line\n")
        assertEquals(AccessMode.ASK, settings.access)
        assertEquals(true, settings.nerd)
    }
}
