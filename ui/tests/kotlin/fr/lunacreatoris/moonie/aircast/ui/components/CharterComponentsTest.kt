package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasTestTag
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.requestFocus
import androidx.compose.ui.unit.em
import fr.lunacreatoris.moonie.aircast.ui.harness.LocaleLayout.textLayout
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastInks
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.FocusInks
import fr.lunacreatoris.moonie.aircast.ui.theme.Inks
import fr.lunacreatoris.moonie.aircast.ui.theme.LocalInks
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import fr.lunacreatoris.moonie.aircast.ui.theme.msp
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import java.util.Locale

/** The charter's shared pieces: inks on chalk, button capitals, titles, the PIN cells, the bar and the fades. */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class CharterComponentsTest {
    @get:Rule
    val compose = createComposeRule()

    @Before
    fun keyMode() = TvInput.useKeyMode()

    private val hasTextLayout = SemanticsMatcher.keyIsDefined(SemanticsActions.GetTextLayoutResult)

    @Test
    fun `focused content takes the inks of chalk, the rest keeps the ground's`() {
        val seen = mutableMapOf<String, Inks>()
        compose.setContent {
            AircastTheme {
                FocusInks(true) { seen["focused"] = LocalInks.current }
                FocusInks(false) { seen["idle"] = LocalInks.current }
            }
        }
        compose.waitForIdle()
        assertEquals(AircastInks.OnChalk, seen["focused"])
        assertEquals(AircastInks.OnGround, seen["idle"])
    }

    @Test
    fun `button labels are written in capitals by the language's rules`() {
        assertEquals("STRASSE", capitals("Straße", Locale.GERMAN))
        assertEquals("İPTAL", capitals("iptal", Locale.forLanguageTag("tr")))
        assertEquals("ALLOW", capitals("Allow", Locale.ENGLISH))
    }

    @Test
    fun `a button draws its label in capitals but is read and found as written`() {
        compose.setContent {
            TvInput.KeyMode { AircastTheme { AircastButton("Allow", {}, Modifier.testTag("button")) } }
        }
        compose.onNodeWithText("Allow").assertExists()
        compose.onNodeWithText("ALLOW").assertDoesNotExist()
        val drawn = compose.onNode(hasAnyAncestor(hasTestTag("button")) and hasTextLayout, useUnmergedTree = true)
        // The label's own layout is cleared from the semantics; the button is found by the text as written.
        drawn.assertDoesNotExist()
    }

    @Test
    fun `a focused button takes the focus and stays clickable`() {
        var clicks = 0
        compose.setContent {
            TvInput.KeyMode {
                AircastTheme {
                    val focus = remember { FocusRequester() }
                    LaunchedEffect(Unit) { focus.requestFocus() }
                    AircastButton("Reset", { clicks++ }, Modifier.focusRequester(focus), kind = ButtonKind.Danger)
                }
            }
        }
        compose.onNodeWithText("Reset").assertIsFocused()
        compose.onNodeWithText("Reset").performClick()
        assertEquals(1, clicks)
    }

    @Test
    fun `a toggle row writes On or Off`() {
        compose.setContent {
            TvInput.KeyMode {
                AircastTheme {
                    Column {
                        ToggleRow("Start on boot", null, on = true, onToggle = {})
                        ToggleRow("Nerd mode", null, on = false, onToggle = {})
                    }
                }
            }
        }
        compose.onNodeWithText("On").assertExists()
        compose.onNodeWithText("Off").assertExists()
    }

    @Test
    fun `a screen title is read once, though drawn with its stroke`() {
        compose.setContent { AircastTheme { ScreenTitle("Settings", Modifier.width(270.mpx).testTag("title")) } }
        val nodes = compose.onAllNodes(hasText("Settings"), useUnmergedTree = true).fetchSemanticsNodes()
        assertEquals(1, nodes.size)
    }

    @Test
    fun `a screen title shrinks rather than split a word, never under its floor`() {
        compose.setContent { AircastTheme { ScreenTitle("Einstellungen", Modifier.width(270.mpx).testTag("title")) } }
        val layout = compose.onNode(hasAnyAncestor(hasTestTag("title")) and hasTextLayout, useUnmergedTree = true).textLayout()
        assertFalse(layout.breaksInsideWord())
        assertTrue(layout.layoutInput.style.fontSize.value < AircastType.Title.fontSize.value)
        assertTrue(layout.layoutInput.style.fontSize.value >= 56.msp.value)
    }

    @Test
    fun `a hero title fits a long name on one line, down to its floor, then ellipsizes`() {
        compose.setContent {
            AircastTheme {
                Column {
                    HeroTitle("Living Room", Modifier.width(1152.mpx).testTag("short"))
                    HeroTitle("Living Room Shield Upstairs", Modifier.width(1152.mpx).testTag("fit"))
                    HeroTitle("The receiver in the big living room upstairs, by the window", Modifier.width(1152.mpx).testTag("long"))
                }
            }
        }
        fun layout(tag: String) = compose.onNode(hasAnyAncestor(hasTestTag(tag)) and hasTextLayout, useUnmergedTree = true).textLayout()
        assertEquals(AircastType.Hero.fontSize, layout("short").layoutInput.style.fontSize)
        val fit = layout("fit")
        assertEquals(1, fit.lineCount)
        assertTrue(fit.layoutInput.style.fontSize.value < AircastType.Hero.fontSize.value)
        assertTrue(fit.layoutInput.style.fontSize.value >= 84.msp.value)
        assertFalse(fit.isLineEllipsized(0))
        val long = layout("long")
        assertEquals(1, long.lineCount)
        assertEquals(84.msp.value, long.layoutInput.style.fontSize.value, 0.01f)
        assertTrue(long.isLineEllipsized(0))
    }

    @Test
    fun `a screen title given a style without a size in sp draws instead of crashing`() {
        // Audit (low): ScreenTitle takes any TextStyle, and fitWords returns a style whose size is unspecified or in
        // em as it is; StrokedText then converts that size to px for its stroke, which throws.
        compose.setContent {
            AircastTheme {
                Column {
                    ScreenTitle("Settings", Modifier.width(270.mpx).testTag("unspecified"), style = TextStyle())
                    ScreenTitle("Settings", Modifier.width(270.mpx).testTag("em"), style = TextStyle(fontSize = 2.em))
                }
            }
        }
        compose.onNodeWithTag("unspecified").assertExists()
        compose.onNodeWithTag("em").assertExists()
    }

    @Test
    fun `the PIN shows one cell per digit`() {
        compose.setContent { AircastTheme { PinDigits(listOf('4', '8', '1', '9')) } }
        for (digit in listOf("4", "8", "1", "9")) compose.onNodeWithText(digit).assertExists()
    }

    @Test
    fun `the countdown bar fills its share, clamped`() {
        compose.setContent {
            AircastTheme {
                Column {
                    CountdownBar(0.5f, Modifier.width(400.mpx).testTag("half"))
                    CountdownBar(2f, Modifier.width(400.mpx).testTag("over"))
                    CountdownBar(-1f, Modifier.width(400.mpx).testTag("under"))
                }
            }
        }
        for (tag in listOf("half", "over", "under")) {
            val bar = compose.onNodeWithTag(tag).fetchSemanticsNode().boundsInRoot
            assertEquals(400.mpx.value * compose.density.density, bar.width, 1f)
            assertEquals(4.mpx.value * compose.density.density, bar.height, 1f)
        }
    }

    @Test
    fun `a state label and the brand show their words`() {
        compose.setContent {
            AircastTheme {
                Column {
                    StateLabel("Ready to receive", StateKind.Success)
                    Brand("AirCast", "0.1.0", 56.mpx)
                    Brand("Other", null, 40.mpx)
                }
            }
        }
        compose.onNodeWithText("Ready to receive").assertExists()
        compose.onNodeWithText("AirCast").assertExists()
        compose.onNodeWithText("0.1.0").assertExists()
        compose.onNodeWithText("Other").assertExists()
    }

    @Test
    fun `state labels take one light tint on the ground and a vivid dot with a darker word on chalk`() {
        val ground = AircastInks.OnGround
        assertEquals(AircastColors.Info to AircastColors.Info, stateColors(StateKind.Info, ground))
        assertEquals(AircastColors.Success to AircastColors.Success, stateColors(StateKind.Success, ground))
        assertEquals(AircastColors.Warning to AircastColors.Warning, stateColors(StateKind.Warning, ground))
        assertEquals(AircastColors.Danger to AircastColors.Danger, stateColors(StateKind.Danger, ground))
        val chalk = AircastInks.OnChalk
        val expected = mapOf(
            StateKind.Info to (0xFF0063A0 to 0xFF0088D6),
            StateKind.Success to (0xFF006E36 to 0xFF009648),
            StateKind.Warning to (0xFFA33F00 to 0xFFE05A00),
            StateKind.Danger to (0xFFBE0F1B to 0xFFE5202B),
        )
        for ((kind, colors) in expected) {
            val (word, dot) = stateColors(kind, chalk)
            assertEquals(kind.name, colors.first.toInt(), word.toArgb())
            assertEquals(kind.name, colors.second.toInt(), dot.toArgb())
        }
    }

    @Test
    fun `a state label reads its colours from the inks it is drawn in`() {
        val seen = mutableMapOf<String, Pair<androidx.compose.ui.graphics.Color, androidx.compose.ui.graphics.Color>>()
        compose.setContent {
            AircastTheme {
                Column {
                    StateLabel("Ready", StateKind.Success)
                    seen["ground"] = stateColors(StateKind.Success, LocalInks.current)
                    FocusInks(true) {
                        StateLabel("Ready on chalk", StateKind.Success)
                        seen["chalk"] = stateColors(StateKind.Success, LocalInks.current)
                    }
                }
            }
        }
        compose.onNodeWithText("Ready").assertExists()
        compose.onNodeWithText("Ready on chalk").assertExists()
        assertEquals(AircastColors.Success to AircastColors.Success, seen["ground"])
        assertEquals(AircastInks.OnChalk.success to AircastInks.OnChalk.successDot, seen["chalk"])
    }

    @Test
    fun `a fading column shows its fades only while more is past an edge, and reveals the focused row`() {
        lateinit var scroll: ScrollState
        val last = FocusRequester()
        compose.setContent {
            TvInput.KeyMode {
                AircastTheme {
                    scroll = rememberScrollState()
                    FadingScrollColumn(scroll, Modifier.height(300.mpx).testTag("list"), "above", "below", 10.mpx) {
                        for (index in 0 until 12) {
                            val requester = if (index == 11) Modifier.focusRequester(last) else Modifier
                            MenuButton("Row $index", {}, requester.revealWhenFocused().testTag("row-$index"))
                        }
                    }
                }
            }
        }
        compose.onNodeWithTag("below").assertExists()
        compose.onNodeWithTag("above").assertDoesNotExist()
        compose.onNodeWithTag("row-11").requestFocus()
        compose.waitForIdle()
        compose.onNodeWithTag("below").assertDoesNotExist()
        compose.onNodeWithTag("above").assertExists()
        val list = compose.onNodeWithTag("list").fetchSemanticsNode().boundsInRoot
        val row = compose.onNodeWithTag("row-11").fetchSemanticsNode().boundsInRoot
        assertTrue("the last row is cut ($row in $list)", row.top >= list.top - 1f && row.bottom <= list.bottom + 1f)
        assertTrue(scroll.value > 0)
    }
}
