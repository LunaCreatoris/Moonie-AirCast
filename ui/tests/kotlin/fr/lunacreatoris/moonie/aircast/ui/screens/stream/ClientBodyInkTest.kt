package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.v2.runComposeUiTest
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.unit.Dp
import fr.lunacreatoris.moonie.aircast.core.ClientName
import fr.lunacreatoris.moonie.aircast.ui.harness.GoldenHarness
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.StreamFixtures.HostileNames
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import java.io.File
import javax.imageio.ImageIO
import kotlin.math.roundToInt

/**
 * The body of Connection lost and No picture, with a client name whose combining marks hang under the last line:
 * read from the pixels, the body cuts that ink half the gap under its box, so the countdown or the buttons below
 * stay clear. Today's translations always follow the name with more text, so the marks fall between the body's
 * own lines; a shorter sentence would put them on the last line, and this case is that one.
 */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class ClientBodyInkTest {
    @get:Rule
    val tmp = TemporaryFolder()

    private val tag = "client-body"

    private fun check(style: TextStyle, gap: Dp) {
        val name = ClientName.display(HostileNames.STACKED_MARKS_BELOW)
        val content = @Composable {
            Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(gap)) {
                ClientBody(name, style = style, inkBelow = gap / 2, modifier = Modifier.testTag(tag))
                Box(Modifier.size(1.mpx))
            }
        }
        var body = Rect.Zero
        var gapPx = 0f
        TvInput.useKeyMode()
        runComposeUiTest {
            setContent { TvInput.KeyMode { AircastTheme { content() } } }
            waitForIdle()
            body = onNodeWithTag(tag, useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
            gapPx = with(density) { gap.toPx() }
        }
        val file = File(tmp.root, "body.png")
        GoldenHarness.render(file, content = content)
        val image = ImageIO.read(file)
        val left = body.left.roundToInt()
        val right = body.right.roundToInt()
        val bodyBottom = body.bottom.roundToInt()
        val clipLine = (body.bottom + gapPx / 2).roundToInt()
        val nextTop = (body.bottom + gapPx).roundToInt()
        assertEquals("the band between the clip line and the next element holds ink", 0, InkPixels.count(image, left, clipLine, right, nextTop))
        assertTrue("no mark hangs below the body: the test lost its case", InkPixels.count(image, left, bodyBottom, right, clipLine) > 0)
    }

    @Test
    fun `marks under the last line of connection lost's body stop before the countdown`() = check(AircastType.Lead, LOST_GAP)

    @Test
    fun `marks under the last line of no picture's body stop before the buttons`() = check(AircastType.Body, NO_PICTURE_GAP)
}
