package fr.lunacreatoris.moonie.aircast.ui.screens.controls

import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.ComposeUiTest
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasTestTag
import androidx.compose.ui.test.onRoot
import fr.lunacreatoris.moonie.aircast.core.fake.FakeEngine
import fr.lunacreatoris.moonie.aircast.core.fake.FakeScenario
import fr.lunacreatoris.moonie.aircast.ui.harness.LocaleLayout
import fr.lunacreatoris.moonie.aircast.ui.harness.LocaleLayout.textLayout
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/**
 * The quick menu and the nerd strip in every language: each fits between the TV's safe side margins, and no
 * label is cut short.
 */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class ControlsLayoutTest {
    private val hasTextLayout = SemanticsMatcher.keyIsDefined(SemanticsActions.GetTextLayoutResult)

    private fun inside(tag: String) = hasTestTag(tag) or hasAnyAncestor(hasTestTag(tag))

    private fun ComposeUiTest.bounds(tag: String): Rect =
        onNode(hasTestTag(tag), useUnmergedTree = true).fetchSemanticsNode().boundsInRoot

    /** Fails when [rect] leaves the screen's width minus the safe side margins. */
    private fun ComposeUiTest.assertInsideSafeWidth(tag: String, what: String, rect: Rect) {
        val screen = onRoot().fetchSemanticsNode().boundsInRoot
        val side = with(density) { SAFE_SIDE.toPx() }
        assertTrue(
            "$tag: $what leaves the safe width ($rect on a ${screen.width} px wide screen)",
            rect.left >= screen.left + side - 1f && rect.right <= screen.right - side + 1f,
        )
    }

    /** Fails when a text inside [container] is ellipsized. */
    private fun ComposeUiTest.assertNoTextCut(tag: String, container: String) {
        val texts = onAllNodes(inside(container) and hasTextLayout, useUnmergedTree = true)
        val count = texts.fetchSemanticsNodes().size
        assertTrue("$tag: no text found in $container", count > 0)
        for (index in 0 until count) {
            val layout = texts[index].textLayout()
            val cut = (0 until layout.lineCount).any { layout.isLineEllipsized(it) }
            assertFalse("$tag: \"${layout.layoutInput.text}\" is cut short", cut)
        }
    }

    private fun ComposeUiTest.assertMenuFits(tag: String) {
        assertInsideSafeWidth(tag, "the quick menu", bounds(QuickMenuTags.BAR))
        for (item in QuickMenuItem.entries) {
            val rect = bounds(QuickMenuTags.item(item))
            assertInsideSafeWidth(tag, "the quick menu's ${item.name}", rect)
            assertTrue("$tag: ${item.name} sticks out of the menu", bounds(QuickMenuTags.BAR).let {
                rect.left >= it.left - 1f && rect.right <= it.right + 1f
            })
        }
        val hint = bounds(QuickMenuTags.HINT)
        assertTrue("$tag: the hint is wider than the menu", hint.width <= bounds(QuickMenuTags.BAR).width + 1f)
        assertNoTextCut(tag, QuickMenuTags.BAR)
    }

    @Test
    fun `the quick menu fits the safe width in every language`() = LocaleLayout.check({
        ControlsSamples.Overlay(open = true)
    }) { tag -> assertMenuFits(tag) }

    @Test
    fun `the quick menu with Unmute, nerd mode on and the widest offset fits in every language`() = LocaleLayout.check({
        ControlsSamples.Overlay(
            menu = ControlsSamples.menu(nerd = true, muted = true, avOffsetMs = -500),
            open = true,
            focus = QuickMenuItem.AvSync,
            avEditing = true,
        )
    }) { tag -> assertMenuFits(tag) }

    @Test
    fun `the nerd strip of a video with audio fits the safe width in every language`() = LocaleLayout.check({
        ControlsSamples.Overlay(nerd = ControlsSamples.nerd(ControlsSamples.lowFpsStats), history = ControlsSamples.lowHistory)
    }) { tag ->
        assertInsideSafeWidth(tag, "the nerd strip", bounds(NERD_STRIP_TAG))
        assertNoTextCut(tag, NERD_STRIP_TAG)
    }

    @Test
    fun `the nerd strip of an audio-only stream fits the safe width in every language`() = LocaleLayout.check({
        val audio = FakeEngine(FakeScenario.AudioProgress).state.value
        ControlsSamples.Overlay(nerd = ControlsSamples.nerd(ControlsSamples.audioOnlyStats, audio))
    }) { tag ->
        assertInsideSafeWidth(tag, "the nerd strip", bounds(NERD_STRIP_TAG))
        assertNoTextCut(tag, NERD_STRIP_TAG)
    }

    @Test
    fun `the nerd strip and the quick menu sit inside the safe margins at the top and bottom`() = LocaleLayout.check({
        ControlsSamples.Overlay(nerd = ControlsSamples.nerd(ControlsSamples.videoAudioStats), open = true)
    }) { tag ->
        val screen = onRoot().fetchSemanticsNode().boundsInRoot
        val top = with(density) { SAFE_TOP.toPx() }
        val side = with(density) { SAFE_SIDE.toPx() }
        val strip = bounds(NERD_STRIP_TAG)
        assertTrue("$tag: the strip is not at the safe top left ($strip)", strip.top >= top - 1f && strip.left >= side - 1f)
        val menu = bounds(QuickMenuTags.BAR)
        assertTrue("$tag: the menu is under the safe bottom margin ($menu)", menu.bottom <= screen.bottom - top + 1f)
    }
}
