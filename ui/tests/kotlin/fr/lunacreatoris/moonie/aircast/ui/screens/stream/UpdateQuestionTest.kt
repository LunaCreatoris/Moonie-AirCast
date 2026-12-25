package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.activity.ComponentActivity
import androidx.compose.runtime.Composable
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assert
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.pressKey
import androidx.compose.ui.semantics.SemanticsProperties
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import org.junit.Assert.assertEquals
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/** The update question and the Home sign of a newer version. */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class UpdateQuestionTest {
    @get:Rule
    val compose = createAndroidComposeRule<ComponentActivity>()

    @Before
    fun keyMode() = TvInput.useKeyMode()

    private val answers = mutableListOf<Boolean>()
    private var later = 0

    private fun show(content: @Composable () -> Unit) {
        compose.setContent { TvInput.KeyMode { AircastTheme { content() } } }
        compose.waitForIdle()
    }

    private fun question() = show { UpdateQuestion(onAnswer = { answers += it }, onLater = { later++ }) }

    private fun press(key: Key) {
        compose.onRoot().performKeyInput { pressKey(key) }
        compose.waitForIdle()
    }

    @Test
    fun `the question focuses Check automatically first, and OK answers yes`() {
        question()
        compose.onNodeWithText("Check for updates automatically?").assertExists()
        compose.onNodeWithTag(UpdateQuestionTags.YES).assertIsFocused()
        press(Key.DirectionCenter)
        assertEquals(listOf(true), answers)
        assertEquals(0, later)
    }

    @Test
    fun `right moves to Do not check, and OK answers no`() {
        question()
        press(Key.DirectionRight)
        compose.onNodeWithTag(UpdateQuestionTags.NO).assertIsFocused()
        press(Key.DirectionCenter)
        assertEquals(listOf(false), answers)
    }

    @Test
    fun `Back puts the question off and answers nothing`() {
        question()
        compose.runOnUiThread { compose.activity.onBackPressedDispatcher.onBackPressed() }
        compose.waitForIdle()
        assertEquals(1, later)
        assertEquals(emptyList<Boolean>(), answers)
    }

    @Test
    fun `the first focus can start on Do not check`() {
        show { UpdateQuestion(onAnswer = { answers += it }, onLater = {}, yesFocused = false) }
        compose.onNodeWithTag(UpdateQuestionTags.NO).assertIsFocused()
    }

    @Test
    fun `Home shows the newer version as a sign that takes no focus, and Settings keeps it`() {
        show { HomeScreen(StreamFixtures.home(AccessMode.PIN).copy(update = "9.0.0"), onSettings = {}) }
        compose.onNodeWithText("Version 9.0.0 is available").assertExists()
        compose.onNodeWithTag(HomeTags.UPDATE).assert(SemanticsMatcher.keyNotDefined(SemanticsProperties.Focused))
        compose.onNodeWithTag(HomeTags.SETTINGS).assertIsFocused()
        press(Key.DirectionLeft)
        compose.onNodeWithTag(HomeTags.SETTINGS).assertIsFocused()
    }

    @Test
    fun `Home without a newer version shows no sign`() {
        show { HomeScreen(StreamFixtures.home(AccessMode.PIN), onSettings = {}) }
        compose.onNodeWithTag(HomeTags.UPDATE).assertDoesNotExist()
    }
}
