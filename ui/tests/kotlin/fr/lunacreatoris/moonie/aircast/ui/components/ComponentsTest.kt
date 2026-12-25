package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.pressKey
import androidx.compose.ui.test.requestFocus
import androidx.compose.ui.input.key.Key
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import org.junit.Before
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class ComponentsTest {
    @get:Rule
    val compose = createComposeRule()

    @Before
    fun keyMode() = TvInput.useKeyMode()

    @Test
    fun `link and toggle rows react to OK`() {
        var opened = 0
        var toggled = 0
        compose.setContent {
            TvInput.KeyMode { AircastTheme {
                androidx.compose.foundation.layout.Column {
                    LinkRow("Diagnostics", "hint", null, { opened++ }, Modifier.testTag("link"))
                    ToggleRow("Nerd mode", "hint", on = false, onToggle = { toggled++ }, modifier = Modifier.testTag("toggle"))
                }
            } }
        }
        compose.onNodeWithTag("link").performClick()
        compose.onNodeWithTag("toggle").performClick()
        compose.onNodeWithText("Off").assertExists()
        assertEquals(1, opened)
        assertEquals(1, toggled)
    }

    private fun press(tag: String, key: Key) {
        compose.onNodeWithTag(tag).performKeyInput { pressKey(key) }
        compose.waitForIdle()
    }

    @Test
    fun `a cycle row steps with left and right only in edit mode, entered and left with OK or Back`() {
        val steps = mutableListOf<String>()
        compose.setContent {
            TvInput.KeyMode { AircastTheme {
                EditOverlayHost {
                    CycleRow("Access", null, "PIN", { steps += "prev" }, { steps += "next" }, Modifier.testTag("cycle"))
                }
            } }
        }
        val row = compose.onNodeWithTag("cycle")
        row.requestFocus()
        row.assertIsFocused()
        // Not editing: left and right are not the row's, and nothing dims.
        press("cycle", Key.DirectionLeft)
        press("cycle", Key.DirectionRight)
        assertEquals(emptyList<String>(), steps)
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        // OK enters edit mode: the scrim and the hint show, left and right step.
        press("cycle", Key.DirectionCenter)
        compose.onNodeWithTag(EditTags.SCRIM).assertExists()
        compose.onNodeWithText("Press Back to quit").assertExists()
        press("cycle", Key.DirectionLeft)
        press("cycle", Key.DirectionRight)
        press("cycle", Key.DirectionRight)
        assertEquals(listOf("prev", "next", "next"), steps)
        // OK leaves it.
        press("cycle", Key.DirectionCenter)
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        press("cycle", Key.DirectionRight)
        assertEquals(3, steps.size)
        // Back leaves it too.
        press("cycle", Key.DirectionCenter)
        press("cycle", Key.Back)
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        compose.onNodeWithText("Press Back to quit").assertDoesNotExist()
        press("cycle", Key.DirectionLeft)
        assertEquals(3, steps.size)
        row.assertIsFocused()
    }

    @Test
    fun `losing the focus ends edit mode`() {
        val steps = mutableListOf<String>()
        compose.setContent {
            TvInput.KeyMode { AircastTheme {
                EditOverlayHost {
                    androidx.compose.foundation.layout.Column {
                        CycleRow("Access", null, "PIN", { steps += "prev" }, { steps += "next" }, Modifier.testTag("cycle"))
                        ToggleRow("Nerd mode", null, on = false, onToggle = {}, modifier = Modifier.testTag("toggle"))
                    }
                }
            } }
        }
        compose.onNodeWithTag("cycle").requestFocus()
        press("cycle", Key.DirectionCenter)
        compose.onNodeWithTag(EditTags.SCRIM).assertExists()
        press("cycle", Key.DirectionDown)
        compose.onNodeWithTag("toggle").assertIsFocused()
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        compose.onNodeWithTag("cycle").requestFocus()
        press("cycle", Key.DirectionRight)
        assertEquals(emptyList<String>(), steps)
    }

    @Test
    fun `a stepper steps with left and right in edit mode, and a step at its end does nothing`() {
        var value = 0
        compose.setContent {
            TvInput.KeyMode { AircastTheme {
                EditOverlayHost {
                    StepperRow(
                        "A/V sync",
                        null,
                        "$value ms",
                        { value -= 10 },
                        { value += 10 },
                        Modifier.testTag("stepper"),
                        canIncrease = false,
                    )
                }
            } }
        }
        compose.onNodeWithTag("stepper").requestFocus()
        compose.onNodeWithTag("stepper").assertIsFocused()
        press("stepper", Key.DirectionLeft)
        assertEquals(0, value)
        press("stepper", Key.DirectionCenter)
        press("stepper", Key.DirectionLeft)
        press("stepper", Key.DirectionRight)
        assertEquals(-10, value)
        // In edit mode the marks are drawn, not focused, and keep their descriptions.
        compose.onNodeWithContentDescription("Decrease").assertExists()
        compose.onNodeWithContentDescription("Increase").assertExists()
        press("stepper", Key.DirectionCenter)
        press("stepper", Key.DirectionLeft)
        assertEquals(-10, value)
        // Out of edit mode the marks are not composed: the value stands alone at the row's end.
        compose.onNodeWithContentDescription("Decrease").assertDoesNotExist()
        compose.onNodeWithContentDescription("Increase").assertDoesNotExist()
    }

    @Test
    fun `idle cycle and stepper values end where a link row's value ends`() {
        compose.setContent {
            TvInput.KeyMode { AircastTheme {
                EditOverlayHost {
                    androidx.compose.foundation.layout.Column {
                        LinkRow("Name in AirPlay", null, "Living Room", {}, Modifier.testTag("link"))
                        CycleRow("Access", null, "PIN", {}, {}, Modifier.testTag("cycle"))
                        StepperRow("A/V sync", null, "+20 ms", {}, {}, Modifier.testTag("stepper"))
                    }
                }
            } }
        }
        fun valueEnd(text: String) = compose.onNodeWithText(text, useUnmergedTree = true).fetchSemanticsNode().boundsInRoot.right
        val linkEnd = valueEnd("Living Room")
        assertEquals(linkEnd, valueEnd("PIN"), 1f)
        assertEquals(linkEnd, valueEnd("+20 ms"), 1f)
        compose.onNodeWithContentDescription("Decrease").assertDoesNotExist()
    }

    @Test
    fun `a row starts in edit mode when asked`() {
        compose.setContent {
            TvInput.KeyMode { AircastTheme {
                EditOverlayHost {
                    CycleRow("Access", null, "PIN", {}, {}, Modifier.testTag("cycle"), initiallyEditing = true)
                }
            } }
        }
        compose.onNodeWithTag(EditTags.SCRIM).assertExists()
        compose.onNodeWithTag(EditTags.HINT).assertExists()
    }

    @Test
    fun `section nav selects on OK and on focus`() {
        val picked = mutableListOf<SettingsSection>()
        compose.setContent {
            TvInput.KeyMode { AircastTheme {
                SectionNav(SettingsSection.entries, SettingsSection.Receiver, { it.name }, { picked += it })
            } }
        }
        compose.onNodeWithText("About").performClick()
        compose.onNodeWithText("System").requestFocus()
        assertEquals(listOf(SettingsSection.About, SettingsSection.System), picked.distinct())
    }

    @Test
    fun `buttons, menu buttons and the back link click`() {
        val clicks = mutableListOf<String>()
        compose.setContent {
            TvInput.KeyMode { AircastTheme {
                androidx.compose.foundation.layout.Column {
                    AircastButton("Allow", { clicks += "allow" }, kind = ButtonKind.Primary)
                    MenuButton("Mute", { clicks += "mute" })
                    BackLink({ clicks += "back" })
                }
            } }
        }
        compose.onNodeWithText("Allow").performClick()
        compose.onNodeWithText("Mute").performClick()
        compose.onNodeWithText("Back").performClick()
        assertEquals(listOf("allow", "mute", "back"), clicks)
    }
}
