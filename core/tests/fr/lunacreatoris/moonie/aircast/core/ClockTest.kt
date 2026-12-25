package fr.lunacreatoris.moonie.aircast.core

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertTrue

class ClockTest {
    @Test
    fun `manual clock starts at the fixed epoch and only moves forward`() {
        val clock = ManualClock()
        assertEquals(1_767_225_600_000L, clock.nowEpochMs())
        assertEquals(1_767_225_600L, clock.nowEpochS())
        clock.advanceSeconds(2)
        clock.advanceMs(500)
        assertEquals(1_767_225_602_500L, clock.nowEpochMs())
        assertEquals(1_767_225_602L, clock.nowEpochS())
        assertFailsWith<IllegalArgumentException> { clock.advanceMs(-1) }
    }

    @Test
    fun `seconds round down, also before the epoch`() {
        assertEquals(-1L, Clock { -1L }.nowEpochS())
        assertEquals(0L, Clock { 999L }.nowEpochS())
    }

    @Test
    fun `system clock reads the wall clock`() {
        val before = System.currentTimeMillis()
        val now = Clock.System.nowEpochMs()
        assertTrue(now >= before)
    }

    @Test
    fun `manual clock's monotonic time moves with it`() {
        val clock = ManualClock()
        val start = clock.nowMonotonicMs()
        clock.advanceMs(1_500)
        assertEquals(1_500L, clock.nowMonotonicMs() - start)
    }

    @Test
    fun `a wall clock set back leaves the monotonic time going forward`() {
        var wall = 10_000_000L
        val clock = Clock { wall }
        val before = clock.nowMonotonicMs()
        wall -= 3_600_000L
        assertTrue(clock.nowMonotonicMs() >= before)
    }

    @Test
    fun `system monotonic time never goes back`() {
        val first = Clock.System.nowMonotonicMs()
        val second = Clock.System.nowMonotonicMs()
        assertTrue(second >= first)
    }
}
