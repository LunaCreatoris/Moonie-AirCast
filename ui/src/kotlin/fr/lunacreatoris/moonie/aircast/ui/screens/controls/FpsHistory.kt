package fr.lunacreatoris.moonie.aircast.ui.screens.controls

/**
 * The last frame rates of the stream, oldest first, for the nerd strip's mini graph. Immutable: [push] returns
 * a new history that keeps at most [capacity] samples.
 */
class FpsHistory private constructor(val samples: List<Double>, val capacity: Int) {
    constructor(capacity: Int = BARS) : this(emptyList(), capacity)

    init {
        require(capacity > 0) { "an fps history holds at least one sample" }
    }

    /** This history with [framesPerSecond] appended, the oldest sample dropped when full. NaN counts as 0. */
    fun push(framesPerSecond: Double): FpsHistory {
        val sample = if (framesPerSecond.isNaN()) 0.0 else framesPerSecond.coerceAtLeast(0.0)
        return FpsHistory((samples + sample).takeLast(capacity), capacity)
    }

    override fun equals(other: Any?): Boolean =
        other is FpsHistory && other.samples == samples && other.capacity == capacity

    override fun hashCode(): Int = samples.hashCode() * 31 + capacity

    override fun toString(): String = "FpsHistory($samples)"

    companion object {
        /** The graph's bars, as on the mockup. */
        const val BARS: Int = 8

        /** The frame rate that fills a bar. */
        const val FULL_FPS: Double = 60.0

        /** A history holding [samples], oldest first (the last [capacity] kept). */
        fun of(vararg samples: Double, capacity: Int = BARS): FpsHistory =
            samples.fold(FpsHistory(capacity)) { history, fps -> history.push(fps) }

        /**
         * A bar's height as a share of the graph, 0..1: [framesPerSecond] over [FULL_FPS], never below a sixth
         * so a stalled stream still shows a visible bar.
         */
        fun barFraction(framesPerSecond: Double): Float =
            (framesPerSecond / FULL_FPS).coerceIn(1.0 / 6.0, 1.0).toFloat()
    }
}
