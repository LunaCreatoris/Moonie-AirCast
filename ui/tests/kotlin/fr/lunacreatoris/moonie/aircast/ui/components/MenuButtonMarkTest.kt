package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.compose.foundation.layout.Row
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.v2.runComposeUiTest
import fr.lunacreatoris.moonie.aircast.ui.harness.GoldenHarness
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastInks
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import java.awt.image.BufferedImage
import java.io.File
import javax.imageio.ImageIO
import kotlin.math.abs
import kotlin.math.roundToInt

/** The mark under an active menu button shows both at rest and on the chalk fill: read from the pixels. */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class MenuButtonMarkTest {
    @get:Rule
    val tmp = TemporaryFolder()

    /** The pixels of the active button's mark, the button focused if [focused]. */
    private fun mark(focused: Boolean): BufferedImage {
        val content = @Composable {
            val focus = remember { FocusRequester() }
            LaunchedEffect(Unit) { focus.requestFocus() }
            Row {
                MenuButton("Mute", {}, if (focused) Modifier.focusRequester(focus) else Modifier, active = true)
                MenuButton("Restart", {}, if (focused) Modifier else Modifier.focusRequester(focus))
            }
        }
        var bounds = Rect.Zero
        TvInput.useKeyMode()
        runComposeUiTest {
            setContent { TvInput.KeyMode { AircastTheme { content() } } }
            waitForIdle()
            bounds = onNodeWithTag(MenuButtonTags.ACTIVE_MARK, useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
        }
        val file = File(tmp.root, "mark.png")
        GoldenHarness.render(file, content = content)
        val left = bounds.left.roundToInt()
        val top = bounds.top.roundToInt()
        return ImageIO.read(file).getSubimage(left, top, bounds.right.roundToInt() - left, bounds.bottom.roundToInt() - top)
    }

    /** The share (0 to 1) of [image]'s pixels within 24 of [color] on every channel. */
    private fun share(image: BufferedImage, color: Color): Float {
        val target = color.toArgb()
        var found = 0
        for (y in 0 until image.height) {
            for (x in 0 until image.width) {
                val pixel = image.getRGB(x, y)
                if ((0..16 step 8).all { shift -> abs((pixel shr shift and 0xFF) - (target shr shift and 0xFF)) <= 24 }) found++
            }
        }
        return found.toFloat() / (image.width * image.height)
    }

    @Test
    fun `focused, the active mark takes the dark ink of chalk`() {
        val image = mark(focused = true)
        assertTrue("the mark vanishes on chalk", share(image, AircastInks.OnChalk.ink) > 0.5f)
    }

    @Test
    fun `at rest, the active mark is the app colour`() {
        val image = mark(focused = false)
        assertTrue("no app colour under the active button", share(image, AircastColors.App) > 0.5f)
    }
}
