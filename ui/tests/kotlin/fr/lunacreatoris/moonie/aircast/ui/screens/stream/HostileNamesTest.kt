package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import fr.lunacreatoris.moonie.aircast.core.ClientName
import fr.lunacreatoris.moonie.aircast.core.SafeText
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.StreamFixtures.HostileNames
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * The hostile names of the stream goldens reach the worst a client can put on screen once its name is cleaned:
 * if the caps move, these fail rather than the goldens silently pinning a milder case.
 */
class HostileNamesTest {
    /** The runs of combining marks after each base of [shown]. */
    private fun markRuns(shown: String): List<Int> {
        val runs = mutableListOf<Int>()
        shown.codePoints().forEach { cp ->
            if (SafeText.isCombiningMark(cp)) runs[runs.lastIndex]++ else runs += 0
        }
        return runs
    }

    private fun assertCapped(rawName: String) {
        val shown = StreamFixtures.ask(rawName).clientName
        assertEquals(listOf(SafeText.MAX_MARKS_PER_BASE, SafeText.MAX_MARKS_PER_BASE, SafeText.MAX_MARKS_PER_BASE), markRuns(shown))
        assertEquals(shown, StreamFixtures.lost(rawName).clientName)
        assertEquals(shown, StreamFixtures.noPicture(rawName).clientName)
    }

    @Test
    fun `the stacked name keeps exactly the most marks allowed on every base`() = assertCapped(HostileNames.STACKED_MARKS)

    @Test
    fun `the name stacked below keeps exactly the most marks allowed on every base`() =
        assertCapped(HostileNames.STACKED_MARKS_BELOW)

    @Test
    fun `the wide name fills an mDNS label to its last byte`() {
        val shown = StreamFixtures.ask(HostileNames.WIDE).clientName
        assertEquals(ClientName.MAX_BYTES, SafeText.utf8Size(shown))
        assertTrue(HostileNames.WIDE.startsWith(shown))
    }

    @Test
    fun `the right-to-left name loses its override and keeps its letters`() {
        val shown = StreamFixtures.ask(HostileNames.RTL).clientName
        assertFalse(SafeText.hasUnsafe(shown))
        assertEquals(HostileNames.RTL.substring(1), shown)
    }
}
