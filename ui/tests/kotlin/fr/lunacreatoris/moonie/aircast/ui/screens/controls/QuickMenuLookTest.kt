package fr.lunacreatoris.moonie.aircast.ui.screens.controls

import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.foundation.verticalScroll
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.v2.runComposeUiTest
import fr.lunacreatoris.moonie.aircast.ui.harness.GoldenHarness
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastInks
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
import kotlin.math.abs
import kotlin.math.roundToInt

/** What the quick menu's controls look like on chalk and at rest: read from the pixels of a capture. */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class QuickMenuLookTest {
    @get:Rule
    val tmp = TemporaryFolder()

    /** The pixels of [item] in the open menu, with the focus on [focus], the A/V control in edit mode if [avEditing]. */
    private fun image(item: QuickMenuItem, focus: QuickMenuItem, avEditing: Boolean = false): BufferedImage {
        val content = @androidx.compose.runtime.Composable {
            ControlsSamples.Overlay(open = true, focus = focus, avEditing = avEditing)
        }
        var bounds = Rect.Zero
        TvInput.useKeyMode()
        runComposeUiTest {
            setContent { TvInput.KeyMode { AircastTheme { content() } } }
            waitForIdle()
            bounds = onNodeWithTag(QuickMenuTags.item(item)).fetchSemanticsNode().boundsInRoot
        }
        val file = File(tmp.root, "menu.png")
        GoldenHarness.render(file, content = content)
        val left = bounds.left.roundToInt()
        val top = bounds.top.roundToInt()
        return ImageIO.read(file).getSubimage(left, top, bounds.right.roundToInt() - left, bounds.bottom.roundToInt() - top)
    }

    /** How many pixels of [image] are within [tolerance] (0 to 255) of [color] on every channel. */
    private fun count(image: BufferedImage, color: Color, tolerance: Int = 20): Int {
        val target = color.toArgb()
        var found = 0
        for (y in 0 until image.height) {
            for (x in 0 until image.width) {
                val pixel = image.getRGB(x, y)
                val near = (0..16 step 8).all { shift -> abs((pixel shr shift and 0xFF) - (target shr shift and 0xFF)) <= tolerance }
                if (near) found++
            }
        }
        return found
    }

    @Test
    fun `focused, the Disconnect icon takes the dark red of chalk`() {
        // The light red blended into chalk never comes near the dark red, but the dark red's own edges pass
        // through the light one, so only the dark red is counted here.
        val image = image(QuickMenuItem.Disconnect, focus = QuickMenuItem.Disconnect)
        assertTrue("no dark red on the focused Disconnect", count(image, AircastInks.OnChalk.danger) > 0)
    }

    @Test
    fun `at rest, the Disconnect icon is the light red of the ground`() {
        val image = image(QuickMenuItem.Disconnect, focus = QuickMenuItem.Restart)
        assertTrue("no light red on Disconnect at rest", count(image, AircastColors.Danger) > 0)
        assertEquals("dark red at rest", 0, count(image, AircastInks.OnChalk.danger))
    }

    @Test
    fun `focused, the A V control is a square chalk fill, corners included`() {
        val image = image(QuickMenuItem.AvSync, focus = QuickMenuItem.AvSync)
        val ink = AircastColors.Ink.toArgb()
        // One pixel in from each edge, clear of the bounds' rounding.
        val corners = listOf(1 to 1, image.width - 2 to 1, 1 to image.height - 2, image.width - 2 to image.height - 2)
        for ((x, y) in corners) assertEquals("corner $x, $y", Integer.toHexString(ink), Integer.toHexString(image.getRGB(x, y)))
    }

    @Test
    fun `the A V step marks show in the dark ink of chalk only in edit mode`() {
        val dark = AircastInks.OnChalk.ink
        val resting = count(image(QuickMenuItem.AvSync, focus = QuickMenuItem.AvSync), dark, 4)
        val editing = count(image(QuickMenuItem.AvSync, focus = QuickMenuItem.AvSync, avEditing = true), dark, 4)
        assertTrue("the marks add no dark ink in edit mode ($resting at rest, $editing editing)", editing > resting)
    }

    @Test
    fun `the menu measures in a parent of unbounded height, its hint under the row`() = runComposeUiTest {
        // A scrolling column gives an infinite max height: the hint's room must stay unbounded, not a huge number.
        setContent {
            AircastTheme {
                androidx.compose.foundation.layout.Column(
                    androidx.compose.ui.Modifier.verticalScroll(androidx.compose.foundation.rememberScrollState()),
                ) {
                    QuickMenu(ControlsSamples.menu(avOffsetMs = 80), QuickMenuFocus(), {}, {}, {}, {}, {})
                }
            }
        }
        waitForIdle()
        val bar = onNodeWithTag(QuickMenuTags.BAR).fetchSemanticsNode().boundsInRoot
        val sync = onNodeWithTag(QuickMenuTags.item(QuickMenuItem.AvSync), useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
        assertTrue("the menu has no height ($bar)", bar.height > sync.height)
        assertTrue("the A/V control is outside the menu ($sync in $bar)", sync.top >= bar.top && sync.bottom <= bar.bottom)
    }
}
