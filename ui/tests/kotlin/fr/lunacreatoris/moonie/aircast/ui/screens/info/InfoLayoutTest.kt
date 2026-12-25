package fr.lunacreatoris.moonie.aircast.ui.screens.info

import androidx.compose.ui.test.ComposeUiTest
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasTestTag
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.onRoot
import fr.lunacreatoris.moonie.aircast.ui.harness.LocaleLayout
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/**
 * The info screens' lists hold no focusable entry, so nothing can scroll them: every entry must fit inside the
 * screen's 44 px safe area, in every language.
 */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class InfoLayoutTest {
    /** Fails when the node tagged [tag] ends below the bottom safe margin of the screen. */
    private fun ComposeUiTest.assertAboveSafeMargin(locale: String, tag: String) {
        val screen = onRoot().fetchSemanticsNode().boundsInRoot
        val margin = with(density) { 44.mpx.toPx() }
        val node = onNode(hasTestTag(tag), useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
        assertTrue("$locale: $tag ends at ${node.bottom}, past ${screen.bottom - margin}", node.bottom <= screen.bottom - margin + 1f)
    }

    @Test
    fun `every credit fits on the screen in every language`() = LocaleLayout.check({ CreditsScreen({}) }) { locale ->
        for (index in Credits.indices) assertAboveSafeMargin(locale, CreditsTags.entry(index))
    }

    @Test
    fun `the bundled software table fits on the screen in every language`() =
        LocaleLayout.check({ LicenceScreen(onReadFullText = {}, onBack = {}) }) { locale ->
            assertAboveSafeMargin(locale, LicenceSummaryTags.row(BundledSoftware.lastIndex))
        }

    @Test
    fun `the Moon photograph's credit line is the same in every language`() = LocaleLayout.check({ CreditsScreen({}) }) { locale ->
        val credit = hasTestTag(CreditsTags.entry(Credits.lastIndex))
        val title = onAllNodes(hasText(MOON_CREDIT) and hasAnyAncestor(credit), useUnmergedTree = true)
        assertEquals("$locale: the Moon photograph's credit line", 1, title.fetchSemanticsNodes().size)
    }

    private companion object {
        const val MOON_CREDIT = "NASA/Goddard/Arizona State University"
    }
}
