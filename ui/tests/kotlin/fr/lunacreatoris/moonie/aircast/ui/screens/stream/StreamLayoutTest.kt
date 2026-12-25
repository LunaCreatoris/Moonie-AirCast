package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.ComposeUiTest
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasTestTag
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.v2.runComposeUiTest
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.fake.FakeFixtures
import fr.lunacreatoris.moonie.aircast.core.fake.FakeScenario
import fr.lunacreatoris.moonie.aircast.core.ui.NoPictureUiState
import fr.lunacreatoris.moonie.aircast.core.ui.StreamReducers
import fr.lunacreatoris.moonie.aircast.ui.components.AircastButton
import fr.lunacreatoris.moonie.aircast.ui.harness.LocaleLayout
import fr.lunacreatoris.moonie.aircast.ui.harness.LocaleLayout.assertApart
import fr.lunacreatoris.moonie.aircast.ui.harness.LocaleLayout.textLayout
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import fr.lunacreatoris.moonie.aircast.ui.theme.msp
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/**
 * The stream screens' layout in every language of config/locales.txt: the control that opens focused is on screen,
 * side-by-side buttons never overlap, Home's receiver name stays on one line at a readable size, and on the Moon
 * backdrop the controls sit on the veil's solid night while the text stays on the photo.
 */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class StreamLayoutTest {
    private val hasTextLayout = SemanticsMatcher.keyIsDefined(SemanticsActions.GetTextLayoutResult)

    private fun ComposeUiTest.bounds(tag: String): Rect =
        onNode(hasTestTag(tag), useUnmergedTree = true).fetchSemanticsNode().boundsInRoot

    private fun ComposeUiTest.screen(): Rect = onRoot().fetchSemanticsNode().boundsInRoot

    private fun assertInside(tag: String, what: String, inner: Rect, outer: Rect) {
        val inside = inner.left >= outer.left - 1f && inner.top >= outer.top - 1f &&
            inner.right <= outer.right + 1f && inner.bottom <= outer.bottom + 1f
        assertTrue("$tag: $what ($inner) leaves $outer", inside)
    }

    /** The screen opens with [focused] focused, and [focused] lies fully on the screen. */
    private fun opensFocused(content: @Composable () -> Unit, focused: String) = LocaleLayout.check(content) { tag ->
        onNode(hasTestTag(focused), useUnmergedTree = true).assertIsFocused()
        assertInside(tag, focused, bounds(focused), screen())
    }

    @Test
    fun `home opens on Settings`() = opensFocused({ HomeScreen(StreamFixtures.home(AccessMode.PIN), onSettings = {}) }, HomeTags.SETTINGS)

    @Test
    fun `pin opens on Cancel`() = opensFocused({ PinOverlay(StreamFixtures.pin(FakeScenario.WrongPin), onCancel = {}) }, PinTags.CANCEL)

    @Test
    fun `braked pin opens on Close`() = opensFocused(
        { PinBrakedOverlay(StreamReducers.pinBraked(StreamFixtures.settings), onClose = {}) },
        PinTags.CLOSE,
    )

    @Test
    fun `ask opens on Allow`() = opensFocused(
        { AskOverlay(StreamFixtures.ask(), StreamReducers.ASK_TIMEOUT_S, onDecide = { _, _ -> }) },
        AskTags.ALLOW,
    )

    @Test
    fun `connection lost opens on Back to home`() = opensFocused(
        { ConnectionLostScreen(StreamFixtures.lost(), StreamReducers.LOST_RETURN_S, onBackHome = {}) },
        LostTags.HOME,
    )

    @Test
    fun `no picture opens on Restart`() = opensFocused(
        { NoPictureCard(NoPictureUiState(FakeFixtures.MAC.name), onRestart = {}, onDismiss = {}) },
        NoPictureTags.RESTART,
    )

    /** Every button of the row is on screen, and no two of them overlap. */
    private fun buttonsApart(content: @Composable () -> Unit, first: String, second: String) = LocaleLayout.check(content) { tag ->
        val a = bounds(first)
        val b = bounds(second)
        assertApart(tag, "$first and $second", a, b)
        assertInside(tag, first, a, screen())
        assertInside(tag, second, b, screen())
    }

    @Test
    fun `ask's buttons are apart and on screen`() = buttonsApart(
        { AskOverlay(StreamFixtures.ask(), StreamReducers.ASK_TIMEOUT_S, onDecide = { _, _ -> }) },
        AskTags.ALLOW,
        AskTags.DENY,
    )

    // Audit (medium): the client's name comes from any device on the network, unfiltered, up to the engine's 127
    // bytes (AC_NAME_MAX), and Ask's title has no line limit. A name of line feeds grows the title until Allow and
    // Deny leave the screen while Allow keeps the focus, so OK admits a client the viewer cannot see the choice for.
    @Test
    fun `a hostile client name of line feeds keeps ask's buttons on screen`() = LocaleLayout.check({
        AskOverlay(
            StreamFixtures.ask().copy(clientName = "\n".repeat(127)),
            StreamReducers.ASK_TIMEOUT_S,
            onDecide = { _, _ -> },
        )
    }) { tag ->
        val screen = screen()
        for (button in listOf(AskTags.ALLOW, AskTags.DENY)) {
            // Unclipped bounds: boundsInRoot is clipped to the parents, so a button pushed off reads as inside.
            val node = onNode(hasTestTag(button), useUnmergedTree = true).fetchSemanticsNode()
            val at = node.positionInRoot
            val unclipped = Rect(at.x, at.y, at.x + node.size.width, at.y + node.size.height)
            assertInside(tag, button, unclipped, screen)
        }
    }

    /** [tag]'s node bounds, not clipped to its parents (a node pushed off the screen reads as off it). */
    private fun ComposeUiTest.unclipped(tag: String): Rect {
        val node = onNode(hasTestTag(tag), useUnmergedTree = true).fetchSemanticsNode()
        val at = node.positionInRoot
        return Rect(at.x, at.y, at.x + node.size.width, at.y + node.size.height)
    }

    /** A client name built to grow a dialog: line feeds, then a long unbroken word, as raw as the network sends. */
    private val hostileName = "\n".repeat(64) + "W".repeat(63)

    @Test
    fun `a hostile client name keeps connection lost's button on screen`() = LocaleLayout.check({
        ConnectionLostScreen(StreamFixtures.lost().copy(clientName = hostileName), StreamReducers.LOST_RETURN_S, onBackHome = {})
    }) { tag ->
        assertInside(tag, LostTags.HOME, unclipped(LostTags.HOME), screen())
        assertInside(tag, "the title, body and countdown", unclipped(LostTags.CENTRE), photo(screen()))
    }

    @Test
    fun `a hostile client name keeps no picture's buttons on screen`() = LocaleLayout.check({
        NoPictureCard(NoPictureUiState(hostileName), onRestart = {}, onDismiss = {})
    }) { tag ->
        for (button in listOf(NoPictureTags.RESTART, NoPictureTags.BACK)) assertInside(tag, button, unclipped(button), screen())
    }

    @Test
    fun `a long hostile client name keeps ask's buttons on screen`() = LocaleLayout.check({
        AskOverlay(StreamFixtures.ask().copy(clientName = hostileName), StreamReducers.ASK_TIMEOUT_S, onDecide = { _, _ -> })
    }) { tag ->
        for (button in listOf(AskTags.ALLOW, AskTags.DENY)) assertInside(tag, button, unclipped(button), screen())
    }

    @Test
    fun `no picture's buttons are apart and on screen`() = buttonsApart(
        { NoPictureCard(NoPictureUiState(FakeFixtures.MAC.name), onRestart = {}, onDismiss = {}) },
        NoPictureTags.RESTART,
        NoPictureTags.BACK,
    )

    @Test
    fun `a long receiver name shrinks on one line and never below 84 px`() = LocaleLayout.check({
        HomeScreen(StreamFixtures.homeNamed(StreamFixtures.LONG_NAME), onSettings = {})
    }) { tag ->
        val name = onNode(hasAnyAncestor(hasTestTag(HomeTags.NAME)) and hasTextLayout, useUnmergedTree = true).textLayout()
        assertEquals("$tag: the name wraps", 1, name.lineCount)
        assertFalse("$tag: the name is cut", name.isLineEllipsized(0))
        val size = name.layoutInput.style.fontSize.value
        assertTrue("$tag: the name keeps the hero size ($size)", size < AircastType.Hero.fontSize.value)
        assertTrue("$tag: the name shrinks below 84 px ($size)", size >= 84.msp.value - 0.01f)
    }

    @Test
    fun `the longest receiver name ends in an ellipsis at 84 px`() = LocaleLayout.check({
        HomeScreen(StreamFixtures.homeNamed(StreamFixtures.LONGEST_NAME), onSettings = {})
    }) { tag ->
        val name = onNode(hasAnyAncestor(hasTestTag(HomeTags.NAME)) and hasTextLayout, useUnmergedTree = true).textLayout()
        assertEquals("$tag: the name wraps", 1, name.lineCount)
        assertTrue("$tag: the name is not ellipsized", name.isLineEllipsized(0))
        assertEquals("$tag: the name is not at its floor", 84.msp.value, name.layoutInput.style.fontSize.value, 0.01f)
        assertInside(tag, "the name", bounds(HomeTags.NAME), screen())
    }

    /** The solid night of the veil at the top and the bottom of [screen], and the part between them. */
    private fun solidTop(screen: Rect) = screen.copy(bottom = screen.top + screen.height * VEIL_SOLID_TOP)

    private fun solidBottom(screen: Rect) = screen.copy(top = screen.top + screen.height * VEIL_SOLID_BOTTOM)

    private fun photo(screen: Rect) = screen.copy(
        top = screen.top + screen.height * VEIL_SOLID_TOP,
        bottom = screen.top + screen.height * VEIL_SOLID_BOTTOM,
    )

    @Test
    fun `home's controls stand on the solid night and its text on the photo`() {
        for (access in AccessMode.entries) {
            LocaleLayout.check({ HomeScreen(StreamFixtures.home(access), onSettings = {}) }) { tag ->
                val screen = screen()
                onNode(hasTestTag(StreamTags.MOON), useUnmergedTree = true).assertExists()
                assertInside("$tag $access", "the brand", bounds(HomeTags.BRAND), solidTop(screen))
                assertInside("$tag $access", "the access line", bounds(HomeTags.BADGE), solidTop(screen))
                assertInside("$tag $access", "the version and Settings", bounds(HomeTags.BOTTOM), solidBottom(screen))
                assertInside("$tag $access", "the status, name and hint", bounds(HomeTags.CENTRE), photo(screen))
                assertApart("$tag $access", "the brand and the access line", bounds(HomeTags.BRAND), bounds(HomeTags.BADGE))
            }
        }
    }

    @Test
    fun `connection lost's button stands on the solid night and its text on the photo`() = LocaleLayout.check({
        ConnectionLostScreen(StreamFixtures.lost(), StreamReducers.LOST_RETURN_S, onBackHome = {})
    }) { tag ->
        val screen = screen()
        onNode(hasTestTag(StreamTags.MOON), useUnmergedTree = true).assertExists()
        assertInside(tag, "Back to home", bounds(LostTags.BOTTOM), solidBottom(screen))
        assertInside(tag, "the title, body and countdown", bounds(LostTags.CENTRE), photo(screen))
    }

    @Test
    fun `a button row stacks its buttons when they do not fit side by side`() = runComposeUiTest {
        setContent {
            AircastTheme {
                Column {
                    ButtonRow(Modifier.width(900.mpx)) {
                        AircastButton("Restart", onClick = {}, modifier = Modifier.testTag("wide-a"))
                        AircastButton("Back", onClick = {}, modifier = Modifier.testTag("wide-b"))
                    }
                    ButtonRow(Modifier.width(260.mpx)) {
                        AircastButton("Restart", onClick = {}, modifier = Modifier.testTag("narrow-a"))
                        AircastButton("Back", onClick = {}, modifier = Modifier.testTag("narrow-b"))
                    }
                }
            }
        }
        val wideA = bounds("wide-a")
        val wideB = bounds("wide-b")
        assertEquals("side by side", wideA.top, wideB.top, 1f)
        assertEquals("12 px apart", 12.mpx.value * density.density, wideB.left - wideA.right, 1f)
        val narrowA = bounds("narrow-a")
        val narrowB = bounds("narrow-b")
        assertEquals("stacked", 12.mpx.value * density.density, narrowB.top - narrowA.bottom, 1f)
        assertApart("narrow", "stacked buttons", narrowA, narrowB)
    }

    @Test
    fun `the two veils bring the centre to the charter's 78 percent`() {
        val centre = 1f - (1f - VEIL_MIDDLE_ALPHA) * (1f - VEIL_RADIAL_ALPHA)
        assertEquals(VEIL_CENTRE_ALPHA, centre, 0.0001f)
        assertTrue(VEIL_SOLID_TOP < VEIL_OPEN_TOP && VEIL_OPEN_TOP < VEIL_OPEN_BOTTOM && VEIL_OPEN_BOTTOM < VEIL_SOLID_BOTTOM)
    }
}
