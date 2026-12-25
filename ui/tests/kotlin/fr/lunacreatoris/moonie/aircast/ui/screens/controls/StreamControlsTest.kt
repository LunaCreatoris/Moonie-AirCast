package fr.lunacreatoris.moonie.aircast.ui.screens.controls

import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.pressKey
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.fake.FakeEngine
import fr.lunacreatoris.moonie.aircast.core.fake.FakeScenario
import fr.lunacreatoris.moonie.aircast.ui.components.EditTags
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/** The in-stream controls driven with the remote's keys, on the fake engine, a ManualClock and in-memory settings. */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class StreamControlsTest {
    @get:Rule
    val compose = createComposeRule()

    private val clock = ManualClock()
    private val engine = FakeEngine(FakeScenario.Mirroring, clock)
    private lateinit var settings: InMemorySettingsRepository
    private lateinit var state: StreamControlsState

    @Before
    fun keyMode() = TvInput.useKeyMode()

    private fun show(initial: ReceiverSettings = ReceiverSettings(), receiver: ReceiverState? = null) {
        settings = InMemorySettingsRepository(initial)
        state = StreamControlsState(clock)
        // Unconfined: the in-memory store updates at once, so a key's effect is visible right after it.
        val actions = StreamControlsActions(engine, settings, CoroutineScope(Dispatchers.Unconfined), ControlsSamples::config)
        compose.setContent {
            TvInput.KeyMode {
                AircastTheme {
                    val current by settings.settings.collectAsState()
                    val stats by engine.stats.collectAsState()
                    StreamControlsHost(current, stats, actions, state, receiver = receiver)
                }
            }
        }
        compose.waitForIdle()
    }

    private fun press(key: Key) {
        compose.onNodeWithTag(STREAM_CONTROLS_TAG).performKeyInput { pressKey(key) }
        compose.waitForIdle()
    }

    private fun item(item: QuickMenuItem) = compose.onNodeWithTag(QuickMenuTags.item(item))

    private fun avCalls() = engine.calls.filterIsInstance<FakeEngine.Call.SetAvOffset>().map { it.offsetMs }

    @Test
    fun `OK opens the menu on Disconnect`() {
        show()
        compose.onNodeWithTag(QuickMenuTags.BAR).assertDoesNotExist()
        press(Key.DirectionCenter)
        assertTrue(state.menuOpen)
        item(QuickMenuItem.Disconnect).assertIsFocused()
        compose.onNodeWithText("In sync \u00b7 OK, then left / right applies live \u00b7 Back or 5 s idle closes").assertExists()
        // The press that opened the menu did not also disconnect.
        assertFalse(engine.calls.contains(FakeEngine.Call.Disconnect))
    }

    @Test
    fun `other keys do not open the menu`() {
        show()
        press(Key.DirectionRight)
        press(Key.DirectionUp)
        press(Key.Back)
        assertFalse(state.menuOpen)
    }

    @Test
    fun `Back closes the menu and gives the focus back to the layer`() {
        show()
        press(Key.DirectionCenter)
        press(Key.Back)
        assertFalse(state.menuOpen)
        compose.onNodeWithTag(QuickMenuTags.BAR).assertDoesNotExist()
        compose.onNodeWithTag(STREAM_CONTROLS_TAG).assertIsFocused()
        press(Key.DirectionCenter)
        assertTrue(state.menuOpen)
    }

    @Test
    fun `the menu closes after 5 s without a key`() {
        show()
        press(Key.DirectionCenter)
        clock.advanceMs(4_900)
        compose.mainClock.advanceTimeBy(IDLE_POLL_MS * 3)
        assertTrue(state.menuOpen)
        press(Key.DirectionRight)
        clock.advanceMs(4_900)
        compose.mainClock.advanceTimeBy(IDLE_POLL_MS * 3)
        assertTrue("a key restarts the countdown", state.menuOpen)
        clock.advanceMs(100)
        compose.mainClock.advanceTimeBy(IDLE_POLL_MS * 3)
        compose.waitForIdle()
        assertFalse(state.menuOpen)
        compose.onNodeWithTag(QuickMenuTags.BAR).assertDoesNotExist()
    }

    @Test
    fun `right walks Disconnect, Restart, Nerd mode, Mute, then A V, and up or down keep the focus in the bar`() {
        show()
        press(Key.DirectionCenter)
        press(Key.DirectionRight)
        item(QuickMenuItem.Restart).assertIsFocused()
        press(Key.DirectionUp)
        press(Key.DirectionDown)
        item(QuickMenuItem.Restart).assertIsFocused()
        press(Key.DirectionRight)
        item(QuickMenuItem.Nerd).assertIsFocused()
        press(Key.DirectionUp)
        press(Key.DirectionDown)
        item(QuickMenuItem.Nerd).assertIsFocused()
        press(Key.DirectionRight)
        item(QuickMenuItem.Mute).assertIsFocused()
        press(Key.DirectionRight)
        item(QuickMenuItem.AvSync).assertIsFocused()
        press(Key.DirectionRight)
        item(QuickMenuItem.AvSync).assertIsFocused()
        // Not in edit mode, left on A/V moves the focus back, it does not step.
        press(Key.DirectionLeft)
        item(QuickMenuItem.Mute).assertIsFocused()
        assertEquals(emptyList<Int>(), avCalls())
    }

    @Test
    fun `in edit mode, left and right on A V apply live, are stored and clamp`() {
        show(ReceiverSettings(avOffsetMs = 480))
        press(Key.DirectionCenter)
        repeat(4) { press(Key.DirectionRight) }
        press(Key.DirectionCenter)
        repeat(3) { press(Key.DirectionRight) }
        assertEquals(listOf(490, 500, 500), avCalls())
        assertEquals(500, settings.settings.value.avOffsetMs)
        compose.onNodeWithText("+500 ms").assertExists()
        compose.onNodeWithText("Sound later \u00b7 OK, then left / right applies live \u00b7 Back or 5 s idle closes").assertExists()
        repeat(101) { press(Key.DirectionLeft) }
        assertEquals(-500, settings.settings.value.avOffsetMs)
        assertEquals(-500, avCalls().last())
        compose.onNodeWithText("\u2212500 ms").assertExists()
        compose.onNodeWithText("Picture later \u00b7 OK, then left / right applies live \u00b7 Back or 5 s idle closes").assertExists()
    }

    /** Opens the menu and walks to the A/V control, not in edit mode. */
    private fun openOnAvSync() {
        press(Key.DirectionCenter)
        repeat(4) { press(Key.DirectionRight) }
        item(QuickMenuItem.AvSync).assertIsFocused()
    }

    @Test
    fun `OK on A V enters edit mode, which dims the rest and shows the hint, and OK leaves it`() {
        show()
        openOnAvSync()
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        press(Key.DirectionCenter)
        compose.onNodeWithTag(EditTags.SCRIM).assertExists()
        compose.onNodeWithText("Press Back to quit").assertExists()
        press(Key.DirectionLeft)
        assertEquals(listOf(-10), avCalls())
        item(QuickMenuItem.AvSync).assertIsFocused()
        press(Key.DirectionCenter)
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        press(Key.DirectionLeft)
        item(QuickMenuItem.Mute).assertIsFocused()
        assertEquals(listOf(-10), avCalls())
        assertTrue(state.menuOpen)
    }

    @Test
    fun `Back first leaves A V edit mode, a second Back closes the menu`() {
        show()
        openOnAvSync()
        press(Key.DirectionCenter)
        press(Key.Back)
        assertTrue(state.menuOpen)
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        item(QuickMenuItem.AvSync).assertIsFocused()
        press(Key.DirectionRight)
        assertEquals(emptyList<Int>(), avCalls())
        press(Key.Back)
        assertFalse(state.menuOpen)
    }

    @Test
    fun `the idle close still runs in edit mode, and the menu opens again out of edit mode`() {
        show()
        openOnAvSync()
        press(Key.DirectionCenter)
        press(Key.DirectionRight)
        clock.advanceMs(4_900)
        compose.mainClock.advanceTimeBy(IDLE_POLL_MS * 3)
        assertTrue("a key in edit mode restarts the countdown", state.menuOpen)
        clock.advanceMs(200)
        compose.mainClock.advanceTimeBy(IDLE_POLL_MS * 3)
        compose.waitForIdle()
        assertFalse(state.menuOpen)
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        openOnAvSync()
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        press(Key.DirectionRight)
        assertEquals(listOf(10), avCalls())
    }

    @Test
    fun `mute toggles for the session and is never stored`() {
        val initial = ReceiverSettings(avOffsetMs = 30)
        show(initial)
        press(Key.DirectionCenter)
        repeat(3) { press(Key.DirectionRight) }
        press(Key.DirectionCenter)
        assertTrue(state.muted)
        compose.onNodeWithText("Unmute").assertExists()
        press(Key.DirectionCenter)
        assertFalse(state.muted)
        compose.onNodeWithText("Mute").assertExists()
        assertEquals(
            listOf(FakeEngine.Call.SetMuted(true), FakeEngine.Call.SetMuted(false)),
            engine.calls.filterIsInstance<FakeEngine.Call.SetMuted>(),
        )
        assertEquals(initial, settings.settings.value)
    }

    @Test
    fun `nerd mode is stored and shows the strip`() {
        show()
        compose.onNodeWithTag(NERD_STRIP_TAG).assertDoesNotExist()
        press(Key.DirectionCenter)
        repeat(2) { press(Key.DirectionRight) }
        press(Key.DirectionCenter)
        assertTrue(settings.settings.value.nerd)
        compose.onNodeWithTag(NERD_STRIP_TAG).assertExists()
        compose.onNodeWithText("59.8 fps").assertExists()
        compose.onNodeWithText("1080p H.264 hw").assertExists()
        compose.onNodeWithText("3 drops").assertExists()
        compose.onNodeWithText("A/V +0").assertExists()
        press(Key.DirectionCenter)
        assertFalse(settings.settings.value.nerd)
        compose.onNodeWithTag(NERD_STRIP_TAG).assertDoesNotExist()
    }

    @Test
    fun `over audio only the strip shows the audio figures and no video`() {
        show(ReceiverSettings(nerd = true), FakeEngine(FakeScenario.AudioProgress).state.value)
        compose.onNodeWithText("AAC-ELD").assertExists()
        compose.onNodeWithText("sync 0.0 ms").assertExists()
        compose.onNodeWithText("0 underruns").assertExists()
        compose.onNodeWithText("59.8 fps").assertDoesNotExist()
        compose.onNodeWithText("A/V +0").assertDoesNotExist()
    }

    @Test
    fun `Disconnect ends the stream and closes the menu`() {
        show()
        press(Key.DirectionCenter)
        press(Key.DirectionCenter)
        assertTrue(engine.calls.contains(FakeEngine.Call.Disconnect))
        assertFalse(state.menuOpen)
    }

    @Test
    fun `Restart closes the menu, stops the engine and starts it again on the stored settings`() {
        val initial = ReceiverSettings(customName = "Den", access = AccessMode.ASK, avOffsetMs = 40)
        show(initial)
        press(Key.DirectionCenter)
        press(Key.DirectionRight)
        press(Key.DirectionCenter)
        assertFalse(state.menuOpen)
        val lifecycle = engine.calls.filter { it is FakeEngine.Call.Stop || it is FakeEngine.Call.Start }
        assertEquals(listOf(FakeEngine.Call.Stop, FakeEngine.Call.Start(ControlsSamples.config(initial))), lifecycle)
        assertFalse("Restart does not disconnect first", engine.calls.contains(FakeEngine.Call.Disconnect))
        assertEquals("nothing is stored", initial, settings.settings.value)
        assertTrue(engine.state.value is ReceiverState.Idle)
    }

    @Test
    fun `the fps graph records each new measure`() {
        show(ReceiverSettings(nerd = true))
        assertEquals(listOf(59.8), state.fpsHistory.samples)
    }
}
