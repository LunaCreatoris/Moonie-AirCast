package fr.lunacreatoris.moonie.aircast.ui.screens.settings

import androidx.compose.runtime.Composable
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.ComposeUiTest
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasTestTag
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.pressKey
import androidx.compose.ui.test.runComposeUiTest
import fr.lunacreatoris.moonie.aircast.core.fake.FakeFixtures
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import fr.lunacreatoris.moonie.aircast.core.ui.SettingId
import fr.lunacreatoris.moonie.aircast.core.ui.SettingRow
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection
import fr.lunacreatoris.moonie.aircast.ui.harness.LocaleLayout
import fr.lunacreatoris.moonie.aircast.ui.harness.LocaleLayout.assertApart
import fr.lunacreatoris.moonie.aircast.ui.harness.LocaleLayout.assertNoBreakInsideWord
import fr.lunacreatoris.moonie.aircast.ui.harness.LocaleLayout.textLayout
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import fr.lunacreatoris.moonie.aircast.ui.theme.msp
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/**
 * The settings screens' layout in English and in every translation of config/locales.txt: the focused row always
 * whole on the screen, inside the board's 44 x 64 px safe area and clear of the edge fades; the titles never split
 * a word at 56 px or more; the buttons apart and on the screen. In English every section fits without scrolling.
 */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class SettingsLayoutTest {
    private val hasTextLayout = SemanticsMatcher.keyIsDefined(SemanticsActions.GetTextLayoutResult)

    /** The node tagged [tag] or one inside it. */
    private fun inside(tag: String) = hasTestTag(tag) or hasAnyAncestor(hasTestTag(tag))

    private fun state(section: SettingsSection) =
        Reducers.settings(section, SettingsFixtures.defaults, SettingsFixtures.app, pairedCount = 3, address = FakeFixtures.ADDRESS)

    private fun focusableRows(section: SettingsSection): List<SettingId> =
        state(section).rows.filter { it !is SettingRow.Info }.map { it.id }

    private fun settings(section: SettingsSection, focus: SettingId? = null): @Composable () -> Unit {
        val state = state(section)
        return { SettingsScreen(state, SettingsFixtures.NoCallbacks, initialFocus = focus) }
    }

    private fun ComposeUiTest.bounds(tag: String): Rect =
        onNode(hasTestTag(tag), useUnmergedTree = true).fetchSemanticsNode().boundsInRoot

    private fun ComposeUiTest.count(tag: String): Int =
        onAllNodes(hasTestTag(tag), useUnmergedTree = true).fetchSemanticsNodes().size

    /** The screen minus the board's padding: 44 px at the top and bottom, 64 px at the sides. */
    private fun ComposeUiTest.safeArea(): Rect {
        val screen = onRoot().fetchSemanticsNode().boundsInRoot
        val (h, v) = with(density) { 64.mpx.toPx() to 44.mpx.toPx() }
        return Rect(screen.left + h, screen.top + v, screen.right - h, screen.bottom - v)
    }

    private fun assertInside(tag: String, what: String, inner: Rect, outer: Rect) {
        val inside = inner.left >= outer.left - 1f && inner.top >= outer.top - 1f &&
            inner.right <= outer.right + 1f && inner.bottom <= outer.bottom + 1f
        assertTrue("$tag: $what leaves its area ($inner outside $outer)", inside)
    }

    /** Asserts the row [id] is focused, drawn whole (not clipped by the list), inside the safe area and clear of the fades. */
    private fun ComposeUiTest.assertRowShown(tag: String, id: SettingId) {
        val node = onNode(hasTestTag(SettingsTags.row(id)), useUnmergedTree = true)
        node.assertIsFocused()
        val shown = node.fetchSemanticsNode().boundsInRoot
        val full = node.fetchSemanticsNode().size
        assertEquals("$tag: row $id is cut by the list", full.height.toFloat(), shown.height, 1f)
        assertInside(tag, "row $id", shown, safeArea())
        for (fade in listOf(SettingsTags.MORE_ABOVE, SettingsTags.MORE_BELOW)) {
            if (count(fade) > 0) assertApart(tag, "row $id and $fade", shown, bounds(fade))
        }
    }

    private fun ComposeUiTest.press(key: Key) {
        onRoot().performKeyInput { pressKey(key) }
        waitForIdle()
    }

    private fun everyRowShown(section: SettingsSection) {
        val rows = focusableRows(section)
        LocaleLayout.check(settings(section, rows.first())) { tag ->
            rows.forEachIndexed { index, id ->
                if (index > 0) press(Key.DirectionDown)
                assertRowShown(tag, id)
            }
        }
    }

    @Test fun `every receiver row shows whole when focused`() = everyRowShown(SettingsSection.Receiver)

    @Test fun `every devices row shows whole when focused`() = everyRowShown(SettingsSection.Devices)

    @Test fun `every video and audio row shows whole when focused`() = everyRowShown(SettingsSection.Playback)

    @Test fun `every system row shows whole when focused`() = everyRowShown(SettingsSection.System)

    @Test fun `every about row shows whole when focused`() = everyRowShown(SettingsSection.About)

    @Test
    fun `the last video and audio row scrolls fully into view`() =
        LocaleLayout.check(settings(SettingsSection.Playback, SettingId.CoverArt)) { tag ->
            assertRowShown(tag, SettingId.CoverArt)
            assertEquals("$tag: a cue of more rows below the last one", 0, count(SettingsTags.MORE_BELOW))
        }

    @Test
    fun `in English every section fits without scrolling`() {
        for (section in SettingsSection.entries) {
            TvInput.useKeyMode()
            runComposeUiTest {
                setContent { TvInput.KeyMode { AircastTheme { settings(section)() } } }
                waitForIdle()
                assertEquals("$section: rows cut below", 0, count(SettingsTags.MORE_BELOW))
                assertEquals("$section: rows cut above", 0, count(SettingsTags.MORE_ABOVE))
                val list = bounds(SettingsTags.ROWS)
                for (row in state(section).rows) {
                    val node = onNode(hasTestTag(SettingsTags.row(row.id)), useUnmergedTree = true).fetchSemanticsNode()
                    assertEquals("$section: row ${row.id} is cut", node.size.height.toFloat(), node.boundsInRoot.height, 1f)
                    assertInside("en", "row ${row.id}", node.boundsInRoot, list)
                }
            }
        }
    }

    /** Asserts the title tagged [titleTag] splits no word and is drawn at 56 px or more. */
    private fun ComposeUiTest.assertTitleFits(tag: String, titleTag: String) {
        val title = onNode(inside(titleTag) and hasTextLayout, useUnmergedTree = true)
        title.assertNoBreakInsideWord(tag)
        val size = title.textLayout().layoutInput.style.fontSize
        assertTrue("$tag: title drawn at $size, under the 56 px floor", size.value >= 56.msp.value - 0.01f)
    }

    @Test
    fun `the settings title splits no word and stays at 56 px or more`() =
        LocaleLayout.check(settings(SettingsSection.Receiver)) { tag -> assertTitleFits(tag, SettingsTags.TITLE) }

    @Test
    fun `the brand stays on the screen, under the nav`() = LocaleLayout.check(settings(SettingsSection.Receiver)) { tag ->
        val brand = onNode(hasTestTag(SettingsTags.BRAND), useUnmergedTree = true).fetchSemanticsNode()
        assertEquals("$tag: the brand is cut", brand.size.height.toFloat(), brand.boundsInRoot.height, 1f)
        assertInside(tag, "the brand", brand.boundsInRoot, safeArea())
        val lastNav = bounds(SettingsTags.nav(SettingsSection.entries.last()))
        assertTrue("$tag: the brand overlaps the nav", brand.boundsInRoot.top >= lastNav.bottom - 1f)
    }

    private fun rename(): @Composable () -> Unit {
        val state = Reducers.rename(FakeFixtures.RECEIVER_NAME, SettingsFixtures.TV_NAME)
        return { RenameScreen(state, {}, {}, {}, {}, caret = false) }
    }

    @Test
    fun `the rename title splits no word and stays at 56 px or more`() =
        LocaleLayout.check(rename()) { tag -> assertTitleFits(tag, RenameTags.TITLE) }

    /** Asserts the buttons tagged [tags] are pairwise apart and each inside the safe area. */
    private fun ComposeUiTest.assertButtonsShown(tag: String, tags: List<String>) {
        val area = safeArea()
        val rects = tags.map { it to bounds(it) }
        for ((name, rect) in rects) {
            val full = onNode(hasTestTag(name), useUnmergedTree = true).fetchSemanticsNode().size
            assertEquals("$tag: $name is cut", full.width.toFloat(), rect.width, 1f)
            assertInside(tag, name, rect, area)
        }
        for (i in rects.indices) {
            for (j in i + 1 until rects.size) assertApart(tag, "${rects[i].first} and ${rects[j].first}", rects[i].second, rects[j].second)
        }
    }

    @Test
    fun `the rename buttons are apart and on the screen`() = LocaleLayout.check(rename()) { tag ->
        assertButtonsShown(tag, listOf(RenameTags.SAVE, RenameTags.USE_TV_NAME, RenameTags.CANCEL))
    }

    @Test
    fun `the reset buttons are apart and on the screen`() = LocaleLayout.check({ ResetScreen({}, {}) }) { tag ->
        assertButtonsShown(tag, listOf(ResetTags.CANCEL, ResetTags.CONFIRM))
    }

    @Test
    fun `the paired devices title splits no word and stays at 56 px or more`() = LocaleLayout.check({
        PairedDevicesScreen(
            Reducers.pairedDevices(FakeFixtures.pairedDevices(SettingsFixtures.nowEpochS), SettingsFixtures.defaults, SettingsFixtures.nowEpochS),
            {},
            { _, _ -> },
            {},
        )
    }) { tag -> assertTitleFits(tag, PairedDevicesTags.TITLE) }
}
