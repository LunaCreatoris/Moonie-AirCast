package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.EventType
import org.junit.Test
import kotlin.test.assertEquals
import kotlin.test.assertNull

class NativeEventTest {
    private fun event(
        code: Int,
        i0: Int = 0,
        i1: Int = 0,
    ) = NativeEvent(code, 1, i0, i1, "", "")

    @Test
    fun `codes decode to their type, unknown codes to null`() {
        EventType.entries.forEach { assertEquals(it, event(it.code).type) }
        assertNull(event(999).type)
        assertNull(event(0).type)
    }

    @Test
    fun `video size is unpacked from i1`() {
        val e = event(EventType.VIDEO_CONFIGURED.code, i1 = (1920 shl 16) or 1080)
        assertEquals(1920, e.width)
        assertEquals(1080, e.height)
        val big = event(EventType.VIDEO_CONFIGURED.code, i1 = (3840 shl 16) or 2160)
        assertEquals(3840, big.width)
        assertEquals(2160, big.height)
    }

    @Test
    fun `PIN keeps its four digits`() {
        assertEquals("0042", event(6, i0 = 42).pin)
        assertEquals("9999", event(6, i0 = 9999).pin)
        assertEquals("0000", event(6, i0 = 0).pin)
        assertEquals("0000", event(6, i0 = -5).pin)
    }
}
