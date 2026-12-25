package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.compose.runtime.Composable
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.v2.runComposeUiTest
import fr.lunacreatoris.moonie.aircast.core.ui.StreamReducers
import fr.lunacreatoris.moonie.aircast.ui.harness.GoldenHarness
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.StreamFixtures.HostileNames
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import java.awt.image.BufferedImage
import java.io.File
import javax.imageio.ImageIO
import kotlin.math.roundToInt

/**
 * A client name stacking the most combining marks allowed rises above the Ask title, or hangs below it; read from
 * the pixels, the title cuts that ink before it reaches the header above or the body below, so both stay whole.
 */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class AskTitleInkTest {
    @get:Rule
    val tmp = TemporaryFolder()

    /** The rendered screen, the title's bounds, the gap and the allowed rise, in pixels. */
    private class Shot(val image: BufferedImage, val title: Rect, val gapPx: Float, val abovePx: Float, val belowPx: Float)

    private fun shot(rawName: String): Shot {
        val content = @Composable {
            AskOverlay(StreamFixtures.ask(rawName), StreamReducers.ASK_TIMEOUT_S, onDecide = { _, _ -> })
        }
        var title = Rect.Zero
        var gapPx = 0f
        var abovePx = 0f
        var belowPx = 0f
        TvInput.useKeyMode()
        runComposeUiTest {
            setContent { TvInput.KeyMode { AircastTheme { content() } } }
            waitForIdle()
            title = onNodeWithTag(AskTags.TITLE, useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
            gapPx = with(density) { ASK_GAP.toPx() }
            abovePx = with(density) { ASK_TITLE_INK_ABOVE.toPx() }
            belowPx = with(density) { ASK_TITLE_INK_BELOW.toPx() }
        }
        val file = File(tmp.root, "ask.png")
        GoldenHarness.render(file, content = content)
        return Shot(ImageIO.read(file), title, gapPx, abovePx, belowPx)
    }

    @Test
    fun `stacked marks stop before the header and still show above the title`() {
        val shot = shot(HostileNames.STACKED_MARKS)
        val left = shot.title.left.roundToInt()
        val right = shot.title.right.roundToInt()
        val titleTop = shot.title.top.roundToInt()
        val headerBottom = (shot.title.top - shot.gapPx).roundToInt()
        val clipLine = (shot.title.top - shot.abovePx).roundToInt()
        assertEquals("the band between the header and the clip line holds ink", 0, InkPixels.count(shot.image, left, headerBottom, right, clipLine))
        assertTrue("no mark rises above the title: the test lost its case", InkPixels.count(shot.image, left, clipLine, right, titleTop) > 0)
    }

    @Test
    fun `marks stacked below stop before the body and still show below the title`() {
        val shot = shot(HostileNames.STACKED_MARKS_BELOW)
        val left = shot.title.left.roundToInt()
        val right = shot.title.right.roundToInt()
        val titleBottom = shot.title.bottom.roundToInt()
        val bodyTop = (shot.title.bottom + shot.gapPx).roundToInt()
        val clipLine = (shot.title.bottom + shot.belowPx).roundToInt()
        assertEquals("the band between the clip line and the body holds ink", 0, InkPixels.count(shot.image, left, clipLine, right, bodyTop))
        assertTrue("no mark hangs below the title: the test lost its case", InkPixels.count(shot.image, left, titleBottom, right, clipLine) > 0)
    }
}
