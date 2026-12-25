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
import kotlinx.coroutines.Dispatchers
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import java.io.ByteArrayOutputStream
import kotlin.coroutines.CoroutineContext
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertSame
import kotlin.test.assertTrue

/** The audio screen's cover: decoded off the composition, bounded to the slot, its shape kept. */
@RunWith(RobolectricTestRunner::class)
class CoverDecodeTest {
    @get:Rule
    val compose = createComposeRule()

    private fun png(width: Int, height: Int): ByteArray {
        val source = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        source.eraseColor(Color.rgb(40, 60, 90))
        return ByteArrayOutputStream().also { source.compress(Bitmap.CompressFormat.PNG, 100, it) }.toByteArray()
    }

    // Runs each task at once on the calling thread, counting them: shows the decode goes through the context.
    private class CountingDispatcher : CoroutineDispatcher() {
        var dispatched = 0

        override fun dispatch(
            context: CoroutineContext,
            block: Runnable,
        ) {
            dispatched++
            block.run()
        }
    }

    @Test
    fun `covers decode on a background dispatcher by default`() {
        var seen: CoroutineContext? = null
        compose.setContent { seen = LocalCoverDecodeContext.current }
        compose.waitForIdle()
        assertSame(Dispatchers.Default, seen)
    }

    @Test
    fun `the cover is decoded through the screen's decode context, then shown`() {
        val dispatcher = CountingDispatcher()
        val audio = StreamFixtures.audio(coverArt = true)
        compose.setContent {
            CompositionLocalProvider(LocalCoverDecodeContext provides dispatcher) { AircastTheme { AudioScreen(audio) } }
        }
        compose.waitForIdle()
        assertTrue(dispatcher.dispatched > 0, "the decode ran on the decode context")
        compose.onNodeWithTag(AudioTags.COVER).assertExists()
    }

    @Test
    fun `the same cover sent again as a new array stays on screen without a new decode`() {
        val dispatcher = CountingDispatcher()
        val base = StreamFixtures.audio(coverArt = true)
        val bytes = png(64, 64)
        var audio by mutableStateOf(base.copy(coverArt = bytes))
        compose.setContent {
            CompositionLocalProvider(LocalCoverDecodeContext provides dispatcher) { AircastTheme { AudioScreen(audio) } }
        }
        compose.waitForIdle()
        val decodes = dispatcher.dispatched
        compose.runOnIdle { audio = base.copy(title = "Again", coverArt = bytes.copyOf()) }
        compose.waitForIdle()
        compose.onNodeWithTag(AudioTags.COVER).assertExists()
        assertEquals(decodes, dispatcher.dispatched, "equal bytes are the same image")
    }

    @Test
    fun `a wide cover keeps its shape within the bound`() {
        val image = assertNotNull(decodeCover(png(3000, 600)))
        assertTrue(image.width <= COVER_MAX_SIDE && image.height <= COVER_MAX_SIDE, "${image.width} x ${image.height}")
        assertEquals(5.0, image.width.toDouble() / image.height, 0.1)
    }

    @Test
    fun `a cover within the bound keeps its size`() {
        val image = assertNotNull(decodeCover(png(600, 400)))
        assertEquals(600 to 400, image.width to image.height)
    }
}
