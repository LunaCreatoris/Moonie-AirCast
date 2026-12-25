package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.v2.runComposeUiTest
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.fake.FakeFixtures
import fr.lunacreatoris.moonie.aircast.core.fake.FakeScenario
import fr.lunacreatoris.moonie.aircast.core.ui.NoPictureUiState
import fr.lunacreatoris.moonie.aircast.core.ui.StreamReducers
import fr.lunacreatoris.moonie.aircast.ui.harness.GoldenHarness
import fr.lunacreatoris.moonie.aircast.ui.harness.MainDispatcherLeak
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import org.junit.Assert.assertEquals
import org.junit.FixMethodOrder
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.junit.runner.RunWith
import org.junit.runners.MethodSorters
import org.robolectric.RobolectricTestRunner
import java.io.File
import javax.imageio.ImageIO
import kotlin.math.roundToInt

/**
 * Every stream screen that focuses a control as it opens is captured with the focus on that control, even after a
 * test that left Compose's main-thread dispatcher stuck (the order of test classes in a Gradle fork is not fixed,
 * so a golden must not depend on it). The focus is read in the captured image, just inside the control's left
 * edge: the chalk fill of a focused control, the ground inside the 1 px outline of one at rest. Methods run in
 * name order.
 */
@OptIn(ExperimentalTestApi::class)
@FixMethodOrder(MethodSorters.NAME_ASCENDING)
@RunWith(RobolectricTestRunner::class)
class StreamFocusGoldensTest {
    @get:Rule
    val tmp = TemporaryFolder()

    private class Screen(val name: String, val focusedTag: String, val content: @Composable () -> Unit)

    private val screens = listOf(
        Screen("stream-home-pin", HomeTags.SETTINGS) { HomeScreen(StreamFixtures.home(AccessMode.PIN), onSettings = {}) },
        Screen("stream-home-ask", HomeTags.SETTINGS) { HomeScreen(StreamFixtures.home(AccessMode.ASK), onSettings = {}) },
        Screen("stream-home-open", HomeTags.SETTINGS) { HomeScreen(StreamFixtures.home(AccessMode.OPEN), onSettings = {}) },
        Screen("stream-home-error", HomeTags.SETTINGS) { HomeScreen(StreamFixtures.homeError(), onSettings = {}) },
        Screen("stream-home-long-name", HomeTags.SETTINGS) {
            HomeScreen(StreamFixtures.homeNamed(StreamFixtures.LONG_NAME), onSettings = {})
        },
        Screen("stream-home-update-available", HomeTags.SETTINGS) {
            HomeScreen(StreamFixtures.home(AccessMode.PIN).copy(update = StreamFixtures.NEWER_VERSION), onSettings = {})
        },
        Screen("stream-home-update-question", UpdateQuestionTags.YES) { UpdateQuestion(onAnswer = {}, onLater = {}) },
        Screen("stream-home-update-question-no-focused", UpdateQuestionTags.NO) {
            UpdateQuestion(onAnswer = {}, onLater = {}, yesFocused = false)
        },
        Screen("stream-pin", PinTags.CANCEL) { PinOverlay(StreamFixtures.pin(), onCancel = {}) },
        Screen("stream-pin-wrong", PinTags.CANCEL) { PinOverlay(StreamFixtures.pin(FakeScenario.WrongPin), onCancel = {}) },
        Screen("stream-pin-braked", PinTags.CLOSE) {
            PinBrakedOverlay(StreamReducers.pinBraked(StreamFixtures.settings), onClose = {})
        },
        Screen("stream-ask", AskTags.ALLOW) { AskOverlay(StreamFixtures.ask(), StreamReducers.ASK_TIMEOUT_S, onDecide = { _, _ -> }) },
        Screen("stream-lost", LostTags.HOME) {
            ConnectionLostScreen(StreamFixtures.lost(), StreamReducers.LOST_RETURN_S, onBackHome = {})
        },
        Screen("stream-no-picture", NoPictureTags.RESTART) {
            NoPictureCard(NoPictureUiState(FakeFixtures.MAC.name), onRestart = {}, onDismiss = {})
        },
    )

    /** Where [screen]'s focused control lies on the TV, in pixels, laid out as the harness lays it out. */
    private fun boundsOf(screen: Screen): Rect {
        var bounds = Rect.Zero
        TvInput.useKeyMode()
        runComposeUiTest {
            setContent {
                TvInput.KeyMode {
                    AircastTheme {
                        Box(Modifier.fillMaxSize().background(AircastColors.Ground)) { screen.content() }
                    }
                }
            }
            bounds = onNodeWithTag(screen.focusedTag).fetchSemanticsNode().boundsInRoot
        }
        return bounds
    }

    @Test
    fun `a1 a previous test leaves the main dispatcher of Compose stuck`() = MainDispatcherLeak.leave()

    @Test
    fun `a2 every stream screen is captured with the focus on the control it focuses`() {
        val ring = AircastColors.Ink.toArgb()
        val missing = screens.filter { screen ->
            val bounds = boundsOf(screen)
            val file = File(tmp.root, "${screen.name}.png")
            GoldenHarness.render(file, content = screen.content)
            val image = ImageIO.read(file)
            image.getRGB(bounds.left.roundToInt() + 2, bounds.center.y.roundToInt()) != ring
        }.map { it.name }
        assertEquals("screens captured without their focus", emptyList<String>(), missing)
    }
}
