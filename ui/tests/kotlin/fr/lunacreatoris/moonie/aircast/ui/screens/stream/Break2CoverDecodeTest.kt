package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import android.graphics.Bitmap
import android.graphics.Color
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import java.io.ByteArrayOutputStream
import kotlin.test.assertNotNull
import kotlin.test.assertTrue

/**
 * Breaker round 2 on the audio screen's cover decoding. Every test here reproduces a hole: it fails on the code
 * as it stands and describes what should happen.
 */
@RunWith(RobolectricTestRunner::class)
class Break2CoverDecodeTest {
    // Hole: decodeCover (AudioScreen.kt) decodes the client's image at its full size, on the main thread, inside
    // composition, with no inSampleSize or size check. The engine accepts covers up to AC_COVER_ART_MAX (4 MiB),
    // and a few kilobytes of PNG or JPEG can describe an image of tens of thousands of pixels a side: at 4 bytes a
    // pixel a 12000 x 12000 cover needs 576 MB, an OutOfMemoryError nothing catches, which crashes the app (and
    // again on each relaunch while the client keeps that cover). The slot is 440 px: the decode should be bounded
    // to a small multiple of it. A 4000 x 4000 image keeps this test light while showing the full-size decode.
    @Test
    fun `break2 a huge cover is decoded down to the slot's size`() {
        val source = Bitmap.createBitmap(4000, 4000, Bitmap.Config.ARGB_8888)
        source.eraseColor(Color.rgb(40, 60, 90))
        val png = ByteArrayOutputStream().also { source.compress(Bitmap.CompressFormat.PNG, 100, it) }.toByteArray()
        source.recycle()
        assertTrue(png.size < 4 * 1024 * 1024, "within the engine's cover limit")
        val image = assertNotNull(decodeCover(png))
        assertTrue(
            image.width <= MAX_COVER_SIDE && image.height <= MAX_COVER_SIDE,
            "decoded at ${image.width} x ${image.height}, more than $MAX_COVER_SIDE px a side",
        )
    }

    private companion object {
        // Twice the 440 px slot: enough for any density the TV may use.
        const val MAX_COVER_SIDE = 880
    }
}
