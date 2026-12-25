package fr.lunacreatoris.moonie.aircast.core

/**
 * The time source of everything that shows or compares a time (countdowns, pairing expiry). Injected, so tests
 * and goldens run on a virtual clock and never read the wall clock.
 *
 * Two readings: [nowEpochMs] is the wall clock, for dates (pairing expiry, log times); [nowMonotonicMs] never
 * goes back, for durations (idle close, countdowns), so a clock set back by a time sync never stretches one.
 */
fun interface Clock {
    /** Milliseconds since the Unix epoch. */
    fun nowEpochMs(): Long

    /** Whole seconds since the Unix epoch. */
    fun nowEpochS(): Long = Math.floorDiv(nowEpochMs(), 1000L)

    /**
     * Milliseconds from an arbitrary origin that never go back, whatever the wall clock does: only differences
     * between two readings mean something. By default the system's monotonic time.
     */
    fun nowMonotonicMs(): Long = systemMonotonicMs()

    companion object {
        /** The system's wall clock and monotonic time, for the app only. */
        val System: Clock = Clock { java.lang.System.currentTimeMillis() }

        /** The system's monotonic time (System.nanoTime), in milliseconds. */
        fun systemMonotonicMs(): Long = Math.floorDiv(java.lang.System.nanoTime(), NANOS_PER_MS)

        private const val NANOS_PER_MS: Long = 1_000_000L
    }
}

/** A clock that only moves when told to: the virtual clock of tests and goldens. */
class ManualClock(startEpochMs: Long = DEFAULT_START_EPOCH_MS) : Clock {
    @Volatile
    private var nowMs: Long = startEpochMs

    override fun nowEpochMs(): Long = nowMs

    /** The virtual clock only moves forward, so its epoch time doubles as its monotonic time. */
    override fun nowMonotonicMs(): Long = nowMs

    /** Moves the clock forward by [ms] milliseconds (never backward). */
    fun advanceMs(ms: Long) {
        require(ms >= 0) { "a manual clock never goes back" }
        nowMs += ms
    }

    /** Moves the clock forward by [seconds] seconds. */
    fun advanceSeconds(seconds: Long) = advanceMs(seconds * 1000L)

    companion object {
        /** 2026-01-01T00:00:00Z: a fixed, readable start for fixtures. */
        const val DEFAULT_START_EPOCH_MS: Long = 1_767_225_600_000L
    }
}
