package fr.lunacreatoris.moonie.aircast.core.ui

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class VideoFitTest {
    private val tv = 1920 to 1080

    private fun fit(
        video: Pair<Int, Int>,
        container: Pair<Int, Int> = tv,
        margin: Int = 0,
    ) = fitRect(container.first, container.second, video.first, video.second, margin)

    @Test
    fun `a phone mirrored in portrait is pillarboxed, centered`() {
        assertEquals(PixelRect(711, 0, 498, 1080), fit(498 to 1080))
        assertEquals(PixelRect(710, 0, 499, 1080), fit(1170 to 2532))
    }

    @Test
    fun `a picture wider than the screen is letterboxed, centered`() {
        assertEquals(PixelRect(0, 96, 1920, 887), fit(2532 to 1170))
        assertEquals(PixelRect(0, 97, 1920, 886), fit(1920 to 886))
    }

    @Test
    fun `a picture of the screen's shape fills it`() {
        assertEquals(PixelRect(0, 0, 1920, 1080), fit(1920 to 1080))
        assertEquals(PixelRect(0, 0, 1920, 1080), fit(1280 to 720))
        assertEquals(PixelRect(0, 0, 1920, 1080), fit(3840 to 2160))
    }

    @Test
    fun `a square or 4 by 3 picture keeps its shape`() {
        assertEquals(PixelRect(420, 0, 1080, 1080), fit(1080 to 1080))
        assertEquals(PixelRect(240, 0, 1440, 1080), fit(1440 to 1080))
    }

    @Test
    fun `an unknown picture size fills the screen`() {
        assertEquals(PixelRect(0, 0, 1920, 1080), fit(0 to 0))
        assertEquals(PixelRect(0, 0, 1920, 1080), fit(0 to 1080))
        assertEquals(PixelRect(0, 0, 1920, 1080), fit(1920 to 0))
        assertEquals(PixelRect(0, 0, 1920, 1080), fit(-498 to 1080))
    }

    @Test
    fun `an empty screen gives an empty rectangle`() {
        assertEquals(PixelRect(0, 0, 0, 0), fit(498 to 1080, container = 0 to 0))
        assertEquals(PixelRect(0, 0, 0, 0), fit(498 to 1080, container = 1920 to 0))
        assertEquals(PixelRect(0, 0, 0, 0), fit(498 to 1080, container = -1 to 1080))
    }

    @Test
    fun `odd sizes round to the nearest pixel and stay inside the screen`() {
        assertEquals(PixelRect(420, 0, 1079, 1079), fit(1 to 1, container = 1919 to 1079))
        assertEquals(PixelRect(0, 1, 3, 1), fit(3 to 1, container = 3 to 3))
        // 1080 * 499 / 1081 = 498.54: rounds up.
        assertEquals(PixelRect(710, 0, 499, 1080), fit(499 to 1081))
        for (w in 1..64) {
            for (h in 1..64) {
                val r = fit(w to h, container = 101 to 57)
                assertTrue(r.left >= 0 && r.top >= 0 && r.left + r.width <= 101 && r.top + r.height <= 57, "$w x $h -> $r")
                assertTrue(r.width == 101 || r.height == 57, "$w x $h does not touch two sides: $r")
            }
        }
    }

    @Test
    fun `an extreme shape keeps at least one pixel`() {
        assertEquals(PixelRect(959, 0, 1, 1080), fit(1 to 100_000))
        assertEquals(PixelRect(0, 539, 1920, 1), fit(100_000 to 1))
    }

    @Test
    fun `huge sizes do not overflow`() {
        assertEquals(PixelRect(0, 0, 1920, 1080), fit(Int.MAX_VALUE to Int.MAX_VALUE / 16 * 9 + 1))
        val r = fitRect(Int.MAX_VALUE, Int.MAX_VALUE, Int.MAX_VALUE, Int.MAX_VALUE / 2)
        assertEquals(Int.MAX_VALUE, r.width)
        assertEquals(Int.MAX_VALUE / 2, r.height)
    }

    @Test
    fun `the phone turning mid-session moves from pillarbox to letterbox and back`() {
        val portrait = fit(886 to 1920)
        val landscape = fit(1920 to 886)
        assertEquals(PixelRect(711, 0, 498, 1080), portrait)
        assertEquals(PixelRect(0, 97, 1920, 886), landscape)
        assertEquals(portrait, fit(886 to 1920))
    }

    @Test
    fun `a margin shrinks the area the picture fits in, on every side`() {
        assertEquals(PixelRect(96, 54, 1728, 972), fit(1920 to 1080, margin = 54))
        assertEquals(PixelRect(720, 20, 480, 1040), fit(498 to 1080, margin = 20))
        assertEquals(PixelRect(20, 20, 1880, 1040), fit(0 to 0, margin = 20))
    }

    @Test
    fun `a negative or oversized margin is clamped`() {
        assertEquals(PixelRect(711, 0, 498, 1080), fit(498 to 1080, margin = -10))
        assertEquals(PixelRect(960, 540, 0, 0), fit(498 to 1080, margin = 10_000))
    }

    @Test
    fun `the screen border is a share of the screen's shorter side, rounded`() {
        assertEquals(0, borderMargin(1920, 1080, 0))
        assertEquals(54, borderMargin(1920, 1080, 50))
        assertEquals(108, borderMargin(1920, 1080, 100))
        assertEquals(5, borderMargin(1920, 1080, 5))
        assertEquals(19, borderMargin(3840, 2160, 9))
        // A portrait screen takes its width, the shorter side.
        assertEquals(54, borderMargin(1080, 1920, 50))
    }

    @Test
    fun `the screen border is clamped to its range, and an empty screen has none`() {
        assertEquals(0, borderMargin(1920, 1080, -5))
        assertEquals(108, borderMargin(1920, 1080, 10_000))
        assertEquals(0, borderMargin(0, 1080, 50))
        assertEquals(0, borderMargin(1920, -1, 50))
    }

    @Test
    fun `a 5 percent border fits a full-screen picture inside it`() {
        assertEquals(PixelRect(96, 54, 1728, 972), fit(1920 to 1080, margin = borderMargin(1920, 1080, 50)))
    }
}
