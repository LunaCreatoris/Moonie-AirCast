package fr.lunacreatoris.moonie.aircast.ui.harness

import androidx.compose.runtime.Composable
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.ComposeUiTest
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.SemanticsNodeInteraction
import androidx.compose.ui.test.v2.runComposeUiTest
import androidx.compose.ui.text.TextLayoutResult
import fr.lunacreatoris.moonie.aircast.ui.components.breaksInsideWord
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue

/**
 * Layout checks run in every language: English, then each translation of config/locales.txt, on the goldens' TV.
 * A translation is longer than English more often than not, so a layout that holds in one language only is a bug.
 */
@OptIn(ExperimentalTestApi::class)
object LocaleLayout {
    /**
     * Shows [content] in English and in each translation, and runs [check] on it with the locale's tag ("en" for
     * English). Fails when Gradle passed no translation, so the check never silently covers English alone.
     */
    fun check(content: @Composable () -> Unit, check: ComposeUiTest.(tag: String) -> Unit) {
        val locales = GoldenHarness.locales
        assertTrue("aircast.locales is empty: no translation to check", locales.isNotEmpty())
        show("en", content, check)
        for (locale in locales) GoldenHarness.inLocale(locale.qualifier) { show(locale.tag, content, check) }
    }

    private fun show(tag: String, content: @Composable () -> Unit, check: ComposeUiTest.(tag: String) -> Unit) {
        TvInput.useKeyMode()
        runComposeUiTest {
            setContent { TvInput.KeyMode { AircastTheme { content() } } }
            waitForIdle()
            check(tag)
        }
    }

    /** The text layout of this text node, as its semantics report it. */
    fun SemanticsNodeInteraction.textLayout(): TextLayoutResult {
        val results = mutableListOf<TextLayoutResult>()
        val action = fetchSemanticsNode().config[SemanticsActions.GetTextLayoutResult].action
        checkNotNull(action) { "the node has no text layout" }.invoke(results)
        return results.single()
    }

    /** Fails when this text node breaks a line inside a word. */
    fun SemanticsNodeInteraction.assertNoBreakInsideWord(tag: String) {
        val layout = textLayout()
        assertFalse("$tag: \"${layout.layoutInput.text}\" breaks inside a word", layout.breaksInsideWord())
    }

    /** Fails when [a] and [b] overlap by more than a rounding pixel. */
    fun assertApart(tag: String, what: String, a: Rect, b: Rect) {
        val overlap = a.intersect(b)
        val overlaps = overlap.width > 1f && overlap.height > 1f
        assertFalse("$tag: $what overlap ($a, $b)", overlaps)
    }
}
