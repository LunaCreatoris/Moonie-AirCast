package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.activity.ComponentActivity
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.pressKey
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.StreamStats
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.VideoStats
import fr.lunacreatoris.moonie.aircast.core.ui.NoPictureReducers.NO_PICTURE_AFTER_MS
import fr.lunacreatoris.moonie.aircast.core.ui.NoPictureUiState
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/** The "No picture yet" card with the remote's keys, and its watch on a ManualClock. */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class NoPictureCardTest {
    @get:Rule
    val compose = createAndroidComposeRule<ComponentActivity>()

    private var restarts = 0
    private var dismissals = 0

    @Before
    fun keyMode() = TvInput.useKeyMode()

    private fun show(state: NoPictureUiState = NoPictureUiState("MacBook Pro")) {
        compose.setContent {
            TvInput.KeyMode {
                AircastTheme { NoPictureCard(state, onRestart = { restarts++ }, onDismiss = { dismissals++ }) }
            }
        }
        compose.waitForIdle()
    }

    private fun press(key: Key) {
        compose.onRoot().performKeyInput { pressKey(key) }
        compose.waitForIdle()
    }

    @Test
    fun `Restart takes the focus and OK restarts`() {
        show()
        compose.onNodeWithText("No picture yet").assertExists()
        compose.onNodeWithTag(NoPictureTags.RESTART).assertIsFocused()
        press(Key.DirectionCenter)
        assertEquals(1, restarts)
        assertEquals(0, dismissals)
    }

    @Test
    fun `right reaches Back, which dismisses, and left comes back to Restart`() {
        show()
        press(Key.DirectionRight)
        compose.onNodeWithTag(NoPictureTags.BACK).assertIsFocused()
        press(Key.DirectionRight)
        compose.onNodeWithTag(NoPictureTags.BACK).assertIsFocused()
        press(Key.DirectionLeft)
        compose.onNodeWithTag(NoPictureTags.RESTART).assertIsFocused()
        press(Key.DirectionRight)
        press(Key.DirectionCenter)
        assertEquals(1, dismissals)
        assertEquals(0, restarts)
    }

    @Test
    fun `the remote's Back dismisses`() {
        show()
        compose.runOnUiThread { compose.activity.onBackPressedDispatcher.onBackPressed() }
        compose.waitForIdle()
        assertEquals(1, dismissals)
        assertEquals(0, restarts)
    }

    @Test
    fun `a device with no name is called a device`() {
        show(NoPictureUiState(""))
        compose.onNodeWithText(
            "A device is connected, but no picture has come through. Restart the receiver: the device reconnects and sends a fresh picture.",
        ).assertExists()
    }

    @Test
    fun `the watch shows the card after the delay and hides it with the first frame`() {
        val clock = ManualClock()
        val watch = NoPictureState(clock)
        val mac = ClientInfo("MacBook Pro", "Mac15,7", null)
        val mirroring = ReceiverState.Mirroring(mac, VideoCodec.H264, 1920, 1080)
        watch.onEvent(EngineEvent.ClientConnected(mac))
        watch.onState(mirroring)
        clock.advanceMs(NO_PICTURE_AFTER_MS)
        assertNull("the card waits for the clock to be read", watch.card(mirroring))
        watch.tick()
        assertEquals(NoPictureUiState("MacBook Pro"), watch.card(mirroring))
        watch.onStats(StreamStats(VideoStats(VideoCodec.H264, 1920, 1080, 24.0, 0, 0, 0.0), audio = null))
        assertNull(watch.card(mirroring))
    }

    @Test
    fun `the watch forgets a dismissed card when the stream stops, and a new client starts afresh`() {
        val clock = ManualClock()
        val watch = NoPictureState(clock)
        val mac = ClientInfo("MacBook Pro", "Mac15,7", null)
        val idle = ReceiverState.Idle("Den", null)
        watch.onEvent(EngineEvent.ClientConnected(mac))
        clock.advanceMs(NO_PICTURE_AFTER_MS)
        watch.tick()
        assertEquals(NoPictureUiState("MacBook Pro"), watch.card(idle))
        watch.dismiss()
        assertNull(watch.card(idle))
        watch.onEvent(EngineEvent.VideoStopped(StopReason.ENGINE_STOPPED))
        watch.onEvent(EngineEvent.ClientConnected(mac))
        clock.advanceMs(NO_PICTURE_AFTER_MS)
        watch.tick()
        assertEquals(NoPictureUiState("MacBook Pro"), watch.card(idle))
    }
}
