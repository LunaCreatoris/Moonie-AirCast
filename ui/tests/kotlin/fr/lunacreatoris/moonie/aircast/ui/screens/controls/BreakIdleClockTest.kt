package fr.lunacreatoris.moonie.aircast.ui.screens.controls

import fr.lunacreatoris.moonie.aircast.core.Clock
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import org.junit.Assert.assertTrue
import org.junit.Test

/** Breaker tests: the quick menu's idle close when the wall clock jumps. */
class BreakIdleClockTest {
    /** A wall clock that may be set back, as a network time sync does after boot. */
    private class JumpingClock(var nowMs: Long = ManualClock.DEFAULT_START_EPOCH_MS) : Clock {
        override fun nowEpochMs(): Long = nowMs
    }

    @Test
    fun `break the menu still closes after its idle delay when the clock is set back`() {
        // Expected: the menu closes at most IDLE_CLOSE_MS after the last key, whatever the wall clock does.
        val clock = JumpingClock()
        val state = StreamControlsState(clock)
        state.open()
        clock.nowMs -= 3_600_000L // time sync sets the clock back one hour
        assertTrue("never more than the idle delay left", state.msUntilIdleClose() <= StreamControlsState.IDLE_CLOSE_MS)
    }
}
