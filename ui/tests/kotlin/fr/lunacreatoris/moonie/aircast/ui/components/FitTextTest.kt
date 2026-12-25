package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.compose.foundation.layout.width
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasTestTag
import androidx.compose.ui.test.v2.runComposeUiTest
import androidx.compose.ui.text.TextLayoutResult
import androidx.compose.ui.text.TextMeasurer
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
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

/** Text that never splits a word: the check on a layout, the fitting, and the composable. */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class FitTextTest {
    /** A style with its line height in sp, so the fitting scales it too. */
    private val style = AircastType.Heading
    private val floor = 28.msp

    /** Runs [block] with a text measurer of the test's device. */
    private fun withMeasurer(block: (TextMeasurer) -> Unit) = runComposeUiTest {
        var measurer: TextMeasurer? = null
        setContent { measurer = rememberTextMeasurer() }
        waitForIdle()
        block(checkNotNull(measurer))
    }

    private fun TextMeasurer.layout(text: String, width: Int, size: TextStyle = style): TextLayoutResult =
        measure(text, size, constraints = Constraints(maxWidth = width))

    /** The width [text] takes on one line in [style]. */
    private fun TextMeasurer.oneLine(text: String): Int = measure(text, style).size.width

    @Test
    fun `a word wider than its line is a break inside a word`() = withMeasurer { measurer ->
        val word = "Configurações"
        assertTrue(measurer.layout(word, measurer.oneLine(word) - 10).breaksInsideWord())
    }

    @Test
    fun `wrapping between words is not a break inside a word`() = withMeasurer { measurer ->
        val layout = measurer.layout("Paired devices", measurer.oneLine("devices") + 4)
        assertEquals(2, layout.lineCount)
        assertFalse(layout.breaksInsideWord())
    }

    @Test
    fun `a text that fits keeps its size`() = withMeasurer { measurer ->
        assertEquals(style, fitWords(measurer, "Settings", style, measurer.oneLine("Settings") + 1, floor))
    }

    @Test
    fun `a word too wide shrinks until it fits one line, line height in the same ratio`() = withMeasurer { measurer ->
        val word = "Configurações"
        val width = measurer.oneLine(word) * 9 / 10
        val fitted = fitWords(measurer, word, style, width, floor)
        assertTrue(fitted.fontSize.value < style.fontSize.value)
        assertTrue(fitted.fontSize.value >= floor.value)
        assertEquals(style.lineHeight.value / style.fontSize.value, fitted.lineHeight.value / fitted.fontSize.value, 0.01f)
        val layout = measurer.layout(word, width, fitted)
        assertEquals(1, layout.lineCount)
        assertFalse(layout.breaksInsideWord())
    }

    @Test
    fun `several words wrap between words at their full size`() = withMeasurer { measurer ->
        val width = measurer.oneLine("devices") + 4
        assertEquals(style, fitWords(measurer, "Paired devices", style, width, floor))
    }

    @Test
    fun `a word that cannot fit stops at the floor`() = withMeasurer { measurer ->
        assertEquals(floor.value, fitWords(measurer, "Configurações", style, 40, floor).fontSize.value, 0.001f)
    }

    @Test
    fun `no width to fit in leaves the style as it is`() = withMeasurer { measurer ->
        assertEquals(style, fitWords(measurer, "Configurações", style, Constraints.Infinity, floor))
        assertEquals(style, fitWords(measurer, "Configurações", style, 0, floor))
        val unsized = style.copy(fontSize = TextUnit.Unspecified)
        assertEquals(unsized, fitWords(measurer, "Configurações", unsized, 40, 10.sp))
    }

    @Test
    fun `sizes that cannot be fitted leave the style as it is, without looping`() = withMeasurer { measurer ->
        val word = "Configurações"
        for (size in listOf(0.sp, (-12).sp, Float.NaN.sp, Float.POSITIVE_INFINITY.sp, Float.NEGATIVE_INFINITY.sp, 2.em)) {
            val odd = style.copy(fontSize = size)
            assertEquals("$size", odd, fitWords(measurer, word, odd, 40, floor))
            assertEquals("$size", odd, fitOneLine(measurer, word, odd, 40, floor))
        }
    }

    @Test
    fun `a floor that is not a positive sp size means no shrinking, and a floor above the size is the size`() =
        withMeasurer { measurer ->
            val word = "Configurações"
            for (bad in listOf(0.sp, (-1).sp, Float.NaN.sp, Float.NEGATIVE_INFINITY.sp, Float.POSITIVE_INFINITY.sp, 1.em, TextUnit.Unspecified)) {
                assertEquals("$bad", style.fontSize, fitWords(measurer, word, style, 40, bad).fontSize)
                assertEquals("$bad", style.fontSize, fitOneLine(measurer, word, style, 40, bad).fontSize)
            }
            assertEquals(style.fontSize, fitWords(measurer, word, style, 40, 400.sp).fontSize)
            assertEquals(style.fontSize, fitOneLine(measurer, word, style, 40, 400.sp).fontSize)
        }

    @Test
    fun `absurdly large sizes return promptly, as they are`() = withMeasurer { measurer ->
        // Around 2^25 sp, size minus one step is the size itself: a loop that subtracts steps would never end.
        for (size in listOf(Float.MAX_VALUE.sp, 33_554_432f.sp, (MAX_FIT_SP + 1f).sp)) {
            val huge = style.copy(fontSize = size)
            val started = System.nanoTime()
            assertEquals("$size", huge, fitWords(measurer, "Configurações", huge, 40, floor))
            assertEquals("$size", huge, fitOneLine(measurer, "Configurações", huge, 40, floor))
            assertTrue("$size took too long", System.nanoTime() - started < 5_000_000_000L)
        }
    }

    @Test
    fun `the largest size a fit accepts still stops at its floor`() = withMeasurer { measurer ->
        val big = style.copy(fontSize = MAX_FIT_SP.sp, lineHeight = TextUnit.Unspecified)
        assertEquals(MAX_FIT_SP - 1f, fitOneLine(measurer, "Configurações", big, 40, (MAX_FIT_SP - 1f).sp).fontSize.value, 0.001f)
    }

    @Test
    fun `the fit range reads only finite positive sp sizes`() {
        assertEquals(null, fitRange(Float.MAX_VALUE.sp, 10.sp))
        assertEquals(MAX_FIT_SP to 10f, fitRange(MAX_FIT_SP.sp, 10.sp))
        assertEquals(20f to 10f, fitRange(20.sp, 10.sp))
        assertEquals(20f to 20f, fitRange(20.sp, 30.sp))
        assertEquals(20f to 20f, fitRange(20.sp, 2.em))
        assertEquals(null, fitRange(2.em, 10.sp))
        assertEquals(null, fitRange(TextUnit.Unspecified, 10.sp))
        assertEquals(null, fitRange(0.sp, 10.sp))
        assertEquals(null, fitRange(Float.NaN.sp, 10.sp))
    }

    @Test
    fun `the composable shows a long word on one line in a narrow column`() = runComposeUiTest {
        setContent {
            AircastTheme {
                WordFitText("Configurações", floor, Modifier.width(280.mpx).testTag("fit"), style = AircastType.Title)
            }
        }
        waitForIdle()
        val text = onNode(hasAnyAncestor(hasTestTag("fit")) and SemanticsMatcher.keyIsDefined(SemanticsActions.GetTextLayoutResult), useUnmergedTree = true)
        val layout = text.textLayout()
        assertEquals(1, layout.lineCount)
        assertTrue(layout.layoutInput.style.fontSize.value < AircastType.Title.fontSize.value)
    }

    @Test
    fun `a line height in em is kept as it is, since it follows the size by itself`() = withMeasurer { measurer ->
        val title = AircastType.Title
        val word = "Configurações"
        val fitted = fitWords(measurer, word, title, measurer.measure(word, title).size.width * 9 / 10, floor)
        assertTrue(fitted.fontSize.value < title.fontSize.value)
        assertEquals(title.lineHeight, fitted.lineHeight)
    }

    @Test
    fun `one line text that fits keeps its size`() = withMeasurer { measurer ->
        val hero = AircastType.Hero
        val width = measurer.measure("Living Room", hero).size.width
        assertEquals(hero, fitOneLine(measurer, "Living Room", hero, width, 84.msp))
    }

    @Test
    fun `one line text too wide shrinks until it fits, never under the floor`() = withMeasurer { measurer ->
        val hero = AircastType.Hero
        val name = "Living Room Shield"
        val width = measurer.measure(name, hero).size.width * 8 / 10
        val fitted = fitOneLine(measurer, name, hero, width, 84.msp)
        assertTrue(fitted.fontSize.value < hero.fontSize.value)
        assertTrue(fitted.fontSize.value >= 84.msp.value)
        assertTrue(measurer.measure(name, fitted, softWrap = false, maxLines = 1).size.width <= width)
        assertEquals(84.msp.value, fitOneLine(measurer, name, hero, 40, 84.msp).fontSize.value, 0.001f)
        assertEquals(hero, fitOneLine(measurer, name, hero, Constraints.Infinity, 84.msp))
    }
}
