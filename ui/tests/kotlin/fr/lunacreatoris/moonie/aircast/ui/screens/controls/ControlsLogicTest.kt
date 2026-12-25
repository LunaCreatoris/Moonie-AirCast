package fr.lunacreatoris.moonie.aircast.ui.screens.controls

import fr.lunacreatoris.moonie.aircast.core.ManualClock
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

/** The controls' pure parts: formatting, the fps history and the menu's idle countdown. No Android needed. */
class ControlsLogicTest {
    @Test
    fun `sync values follow the mockup`() {
        assertEquals("+20", ControlsFormat.syncValue(20))
        assertEquals("\u2212120", ControlsFormat.syncValue(-120))
        assertEquals("0", ControlsFormat.syncValue(0))
        assertEquals("+0", ControlsFormat.syncShort(0))
        assertEquals("\u2212500", ControlsFormat.syncShort(-500))
        assertEquals("\u22122147483648", ControlsFormat.syncValue(Int.MIN_VALUE))
    }

    @Test
    fun `the hint leans the way of the offset`() {
        assertEquals(SyncLean.SoundLater, ControlsFormat.lean(10))
        assertEquals(SyncLean.PictureLater, ControlsFormat.lean(-10))
        assertEquals(SyncLean.InSync, ControlsFormat.lean(0))
    }

    @Test
    fun `figures have one decimal whatever the locale`() {
        val saved = java.util.Locale.getDefault()
        try {
            java.util.Locale.setDefault(java.util.Locale.FRANCE)
            assertEquals("59.8", ControlsFormat.fps(59.8))
            assertEquals("12.4", ControlsFormat.megabits(12_400))
            assertEquals("4.1", ControlsFormat.millis(4.1))
            assertEquals("0.0", ControlsFormat.fps(-3.0))
            assertEquals("0.0", ControlsFormat.megabits(-1))
        } finally {
            java.util.Locale.setDefault(saved)
        }
    }

    @Test
    fun `signed latencies and rates have one decimal and the minus sign`() {
        val saved = java.util.Locale.getDefault()
        try {
            java.util.Locale.setDefault(java.util.Locale.FRANCE)
            assertEquals("+0.8", ControlsFormat.signedMillis(0.8))
            assertEquals("\u22121.4", ControlsFormat.signedMillis(-1.4))
            assertEquals("0.0", ControlsFormat.signedMillis(0.0))
            assertEquals("0.0", ControlsFormat.signedMillis(-0.01))
            assertEquals("0.0", ControlsFormat.signedMillis(0.04))
        } finally {
            java.util.Locale.setDefault(saved)
        }
    }

    @Test
    fun `frame rates below 50 are not smooth`() {
        assertTrue(ControlsFormat.smooth(50.0))
        assertFalse(ControlsFormat.smooth(49.9))
    }

    @Test
    fun `the fps history keeps the last eight samples, oldest first`() {
        val history = FpsHistory.of(*DoubleArray(10) { it.toDouble() })
        assertEquals((2..9).map { it.toDouble() }, history.samples)
        assertEquals(listOf(0.0, 0.0), FpsHistory().push(Double.NaN).push(-5.0).samples)
        assertThrows(IllegalArgumentException::class.java) { FpsHistory(0) }
    }

    @Test
    fun `bars are a share of 60 fps, never invisible`() {
        assertEquals(1f, FpsHistory.barFraction(75.0))
        assertEquals(0.5f, FpsHistory.barFraction(30.0))
        assertEquals(1f / 6f, FpsHistory.barFraction(0.0))
    }

    @Test
    fun `the menu closes after 5 s without a key, and a key restarts the countdown`() {
        val clock = ManualClock()
        val state = StreamControlsState(clock)
        assertFalse(state.closeIfIdle())
        state.open()
        clock.advanceMs(4_999)
        assertFalse(state.closeIfIdle())
        state.onKey()
        clock.advanceMs(4_999)
        assertFalse(state.closeIfIdle())
        assertEquals(1, state.msUntilIdleClose())
        clock.advanceMs(1)
        assertTrue(state.closeIfIdle())
        assertFalse(state.menuOpen)
        assertEquals(0, state.msUntilIdleClose())
    }

    @Test
    fun `a key while closed does not arm the countdown`() {
        val clock = ManualClock()
        val state = StreamControlsState(clock)
        clock.advanceSeconds(60)
        state.onKey()
        state.open()
        clock.advanceMs(4_000)
        assertFalse(state.closeIfIdle())
    }

    @Test
    fun `a new state starts unmuted with an empty graph`() {
        val state = StreamControlsState(ManualClock())
        assertFalse(state.muted)
        assertFalse(state.menuOpen)
        assertEquals(emptyList<Double>(), state.fpsHistory.samples)
        state.recordFps(59.8)
        assertEquals(listOf(59.8), state.fpsHistory.samples)
        assertThrows(IllegalArgumentException::class.java) { StreamControlsState(ManualClock(), idleCloseMs = 0) }
    }
}
