package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.width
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
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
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

/** The trait under the open section shows both at rest and on the chalk fill: read from the pixels. */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class SectionNavMarkTest {
    @get:Rule
    val tmp = TemporaryFolder()

    /** The pixels of the open entry's trait, the entry focused if [focused]. */
    private fun mark(focused: Boolean): BufferedImage {
        val content = @Composable {
            val focus = remember { FocusRequester() }
            LaunchedEffect(Unit) { focus.requestFocus() }
            Column(Modifier.width(270.mpx)) {
                SectionNavEntry("Receiver", open = true, onSelect = {}, if (focused) Modifier.focusRequester(focus) else Modifier)
                // Focusing another entry would open it, so the focus at rest goes to a button outside the nav.
                if (!focused) MenuButton("Elsewhere", {}, Modifier.focusRequester(focus))
            }
        }
        var bounds = Rect.Zero
        TvInput.useKeyMode()
        runComposeUiTest {
            setContent { TvInput.KeyMode { AircastTheme { content() } } }
            waitForIdle()
            bounds = onNodeWithTag(SectionNavTags.OPEN_MARK, useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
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
    fun `focused, the open entry's trait takes the dark ink of chalk`() {
        val image = mark(focused = true)
        assertTrue("the mark vanishes on chalk", share(image, AircastInks.OnChalk.ink) > 0.5f)
    }

    @Test
    fun `at rest, the open entry's trait is the app colour`() {
        val image = mark(focused = false)
        assertTrue("no app colour under the open entry", share(image, AircastColors.App) > 0.5f)
    }
}
