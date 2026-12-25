package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import android.graphics.Bitmap
import android.graphics.Color
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import kotlinx.coroutines.CoroutineDispatcher
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import java.io.ByteArrayOutputStream
import kotlin.coroutines.CoroutineContext

/**
 * Breaker round 3 on the round 2 cover decoding (off the main thread through LocalCoverDecodeContext, subsampled
 * with inSampleSize). Every test here reproduces a hole: it fails on the code as it stands and describes what
 * should happen.
 *
 * Round 3 found nothing in decodeCover itself: 1 x N and N x 1 images, odd sizes just over the bound, and PNG
 * headers that declare 100000 x 100000 or Int.MAX_VALUE x 1 over a truncated body all end bounded or null.
 */
@RunWith(RobolectricTestRunner::class)
class Break3CoverDecodeTest {
    @get:Rule
    val compose = createComposeRule()

    private fun png(
        width: Int,
        height: Int,
        color: Int,
    ): ByteArray {
        val source = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        source.eraseColor(color)
        return ByteArrayOutputStream().also { source.compress(Bitmap.CompressFormat.PNG, 100, it) }.toByteArray()
    }

    // Holds every task until the test runs them: a decode that has not finished yet.
    private class HeldDispatcher : CoroutineDispatcher() {
        val held = ArrayDeque<Runnable>()

        override fun dispatch(
            context: CoroutineContext,
            block: Runnable,
        ) {
            held += block
        }

        fun runAll() {
            while (held.isNotEmpty()) held.removeFirst().run()
        }
    }

    // Hole (low): Cover keeps produceState's value across a change of bytes, so while the next track's cover
    // decodes the previous track's cover stays on screen beside the new title (and, for a large image, for as long
    // as the decode takes). The KDoc says the slot shows the music note "while it decodes".
    @Test
    fun `break3 the previous track's cover never shows while the next one decodes`() {
        val decode = HeldDispatcher()
        val base = StreamFixtures.audio(coverArt = true)
        var audio by mutableStateOf(base.copy(title = "First", coverArt = png(64, 64, Color.RED)))
        compose.setContent {
            CompositionLocalProvider(LocalCoverDecodeContext provides decode) { AircastTheme { AudioScreen(audio) } }
        }
        compose.waitForIdle()
        compose.runOnIdle { decode.runAll() }
        compose.waitForIdle()
        compose.onNodeWithTag(AudioTags.COVER).assertExists()

        compose.runOnIdle { audio = base.copy(title = "Second", coverArt = png(64, 64, Color.BLUE)) }
        compose.waitForIdle()
        // The second cover's decode is still held: the slot must not show the first track's image.
        compose.onNodeWithTag(AudioTags.NO_COVER).assertExists()
    }
}
