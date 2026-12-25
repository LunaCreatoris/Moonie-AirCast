package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.assertIsNotFocused
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.pressKey
import androidx.compose.ui.semantics.SemanticsProperties
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.fake.FakeEngine
import fr.lunacreatoris.moonie.aircast.core.fake.FakeFixtures
import fr.lunacreatoris.moonie.aircast.core.fake.FakeScenario
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.ui.NoPictureUiState
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import fr.lunacreatoris.moonie.aircast.core.ui.StreamReducers
import fr.lunacreatoris.moonie.aircast.core.ui.StreamUiState
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import kotlin.coroutines.EmptyCoroutineContext

@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class StreamScreensTest {
    @get:Rule
    val compose = createComposeRule()

    @Before
    fun keyMode() = TvInput.useKeyMode()

    private fun show(content: @Composable () -> Unit) {
        compose.setContent {
            // The cover decodes where the effects run, so it is there once the screen is idle.
            CompositionLocalProvider(LocalCoverDecodeContext provides EmptyCoroutineContext) {
                TvInput.KeyMode { AircastTheme(content) }
            }
        }
    }

    /** Presses [key] on the node that holds the focus, as the remote does. */
    private fun press(key: Key) {
        compose.onNode(SemanticsMatcher.expectValue(SemanticsProperties.Focused, true)).performKeyInput { pressKey(key) }
        compose.waitForIdle()
    }

    /** Lets the countdown read the clock again (its tick runs on the test's frame clock). */
    private fun tick() {
        compose.mainClock.advanceTimeBy(COUNTDOWN_TICK_MS * 2)
    }

    // ---- Home --------------------------------------------------------------------------------------------

    @Test
    fun `home focuses Settings and OK opens it`() {
        var opened = 0
        show { HomeScreen(StreamFixtures.home(AccessMode.PIN), onSettings = { opened++ }) }
        compose.onNodeWithTag(HomeTags.SETTINGS).assertIsFocused()
        press(Key.DirectionCenter)
        assertEquals(1, opened)
    }

    @Test
    fun `home shows the name, the version and the badge of each access mode`() {
        var access by mutableStateOf(AccessMode.PIN)
        show { HomeScreen(StreamFixtures.home(access), onSettings = {}) }
        compose.onNodeWithText("Living Room").assertExists()
        compose.onNodeWithText("v0.1.0 · arm64-v8a").assertExists()
        compose.onNodeWithText("Private · PIN required").assertExists()
        access = AccessMode.ASK
        compose.onNodeWithText("Private · Ask each new device").assertExists()
        access = AccessMode.OPEN
        compose.onNodeWithText("Open · anyone can mirror").assertExists()
    }

    @Test
    fun `home tells when the engine cannot run`() {
        show { HomeScreen(StreamFixtures.homeError(), onSettings = {}) }
        compose.onNodeWithText("Cannot receive · error ${FakeEngine.AC_ERR_NETWORK}").assertExists()
    }

    // ---- PIN -----------------------------------------------------------------------------------------------

    @Test
    fun `pin shows the code and the countdown, focuses Cancel and OK cancels`() {
        var cancelled = 0
        show { PinOverlay(StreamFixtures.pin(), onCancel = { cancelled++ }) }
        for (digit in FakeFixtures.PIN) compose.onNodeWithText(digit.toString()).assertExists()
        compose.onNodeWithText("New code in ${FakeFixtures.PIN_SECONDS_LEFT} s if not entered").assertExists()
        compose.onNodeWithText("Asked once per device, then again after 30 days unused. Manage devices in Settings, Devices.")
            .assertExists()
        compose.onNodeWithTag(PinTags.WRONG).assertDoesNotExist()
        compose.onNodeWithTag(PinTags.CANCEL).assertIsFocused()
        press(Key.Enter)
        assertEquals(1, cancelled)
    }

    @Test
    fun `a wrong code shows the warning`() {
        show { PinOverlay(StreamFixtures.pin(FakeScenario.WrongPin), onCancel = {}) }
        compose.onNodeWithTag(PinTags.WRONG).assertExists()
        compose.onNodeWithText("Wrong code. Enter this new one.").assertExists()
    }

    @Test
    fun `the pairing note follows the pairing length`() {
        val oneDay = Reducers.stream(
            FakeEngine(FakeScenario.Pin).state.value,
            StreamFixtures.settings.copy(pairing = PairingExpiry.Days1),
            StreamFixtures.app,
        ) as StreamUiState.Pin
        var pin by mutableStateOf(oneDay.pin)
        show { PinOverlay(pin, onCancel = {}) }
        compose.onNodeWithText("Asked once per device, then again after 1 day unused. Manage devices in Settings, Devices.")
            .assertExists()
        pin = pin.copy(pairingDays = null)
        compose.onNodeWithText("Asked once per device. Manage devices in Settings, Devices.").assertExists()
    }

    @Test
    fun `the braked overlay shows no code, focuses Close and OK closes`() {
        var closed = 0
        show { PinBrakedOverlay(StreamReducers.pinBraked(StreamFixtures.settings), onClose = { closed++ }) }
        compose.onNodeWithTag(PinTags.CODE).assertDoesNotExist()
        compose.onNodeWithText("Too many wrong codes").assertExists()
        compose.onNodeWithTag(PinTags.CLOSE).assertIsFocused()
        press(Key.DirectionCenter)
        assertEquals(1, closed)
    }

    // ---- Ask -----------------------------------------------------------------------------------------------

    @Test
    fun `ask focuses Allow first and Allow admits the request`() {
        val decisions = mutableListOf<Pair<Int, Boolean>>()
        show { AskOverlay(StreamFixtures.ask(), 30, onDecide = { id, admit -> decisions += id to admit }) }
        compose.onNodeWithText("Allow \u2068MacBook Pro\u2069?").assertExists()
        compose.onNodeWithTag(AskTags.ALLOW).assertIsFocused()
        compose.onNodeWithTag(AskTags.DENY).assertIsNotFocused()
        press(Key.DirectionCenter)
        assertEquals(listOf(FakeFixtures.ASK_REQUEST_ID to true), decisions)
    }

    @Test
    fun `right moves to Deny and Deny refuses the request`() {
        val decisions = mutableListOf<Pair<Int, Boolean>>()
        show { AskOverlay(StreamFixtures.ask(), 30, onDecide = { id, admit -> decisions += id to admit }) }
        press(Key.DirectionRight)
        compose.onNodeWithTag(AskTags.DENY).assertIsFocused()
        press(Key.DirectionCenter)
        assertEquals(listOf(FakeFixtures.ASK_REQUEST_ID to false), decisions)
    }

    @Test
    fun `ask counts down on the clock and denies once at zero`() {
        val clock = ManualClock()
        val decisions = mutableListOf<Pair<Int, Boolean>>()
        compose.mainClock.autoAdvance = false
        show { AskRoute(StreamFixtures.ask(), clock, onDecide = { id, admit -> decisions += id to admit }) }
        tick()
        compose.onNodeWithText("Denied automatically in 30 s").assertExists()
        clock.advanceSeconds(8)
        tick()
        compose.onNodeWithText("Denied automatically in 22 s").assertExists()
        assertTrue(decisions.isEmpty())
        clock.advanceSeconds(22)
        tick()
        compose.onNodeWithText("Denied automatically in 0 s").assertExists()
        clock.advanceSeconds(10)
        tick()
        assertEquals(listOf(FakeFixtures.ASK_REQUEST_ID to false), decisions)
    }

    // ---- Connection lost -----------------------------------------------------------------------------------

    @Test
    fun `connection lost names the device, focuses Back to home and OK goes home`() {
        var home = 0
        show { ConnectionLostScreen(StreamFixtures.lost(), 5, onBackHome = { home++ }) }
        compose.onNodeWithText("\u2068MacBook Pro\u2069 stopped sending. Mirror again from the device to pick up where you left off.")
            .assertExists()
        compose.onNodeWithText("Back to home in 5 s").assertExists()
        compose.onNodeWithTag(LostTags.HOME).assertIsFocused()
        press(Key.DirectionCenter)
        assertEquals(1, home)
    }

    @Test
    fun `connection lost goes home by itself after 5 s on the clock, once`() {
        val clock = ManualClock()
        var home = 0
        compose.mainClock.autoAdvance = false
        show { ConnectionLostRoute(StreamFixtures.lost(), clock, onBackHome = { home++ }) }
        tick()
        compose.onNodeWithText("Back to home in 5 s").assertExists()
        clock.advanceSeconds(2)
        tick()
        compose.onNodeWithText("Back to home in 3 s").assertExists()
        clock.advanceMs(2_999)
        tick()
        compose.onNodeWithText("Back to home in 1 s").assertExists()
        assertEquals(0, home)
        clock.advanceMs(1)
        tick()
        assertEquals(1, home)
        clock.advanceSeconds(30)
        tick()
        tick()
        assertEquals(1, home)
    }

    // ---- Audio ---------------------------------------------------------------------------------------------

    @Test
    fun `audio shows the cover, the track and its progress`() {
        show { AudioScreen(StreamFixtures.audio(coverArt = true), progress = StreamFixtures.progress) }
        compose.onNodeWithTag(AudioTags.COVER).assertExists()
        compose.onNodeWithText("AirPlay audio · from \u2068iPhone\u2069").assertExists()
        compose.onNodeWithText(FakeFixtures.TRACK.title).assertExists()
        compose.onNodeWithText(FakeFixtures.TRACK.artist).assertExists()
        compose.onNodeWithText(FakeFixtures.TRACK.album).assertExists()
        compose.onNodeWithText("1:24").assertExists()
        compose.onNodeWithText("3:41").assertExists()
    }

    @Test
    fun `audio without cover, metadata or progress keeps a readable screen`() {
        val bare = StreamFixtures.audio(coverArt = false).copy(title = null, artist = null, album = null)
        show { AudioScreen(bare) }
        compose.onNodeWithTag(AudioTags.NO_COVER).assertExists()
        compose.onNodeWithTag(AudioTags.PROGRESS).assertDoesNotExist()
        compose.onNodeWithText("Unknown track").assertExists()
    }

    @Test
    fun `unreadable cover bytes fall back to the empty slot`() {
        assertNull(decodeCover(ByteArray(0)))
        assertNull(decodeCover(byteArrayOf(1, 2, 3)))
        show { AudioScreen(StreamFixtures.audio(coverArt = false).copy(coverArt = byteArrayOf(1, 2, 3))) }
        compose.onNodeWithTag(AudioTags.NO_COVER).assertExists()
    }

    @Test
    fun `audio takes its progress from the state`() {
        val playing = StreamFixtures.audio(scenario = FakeScenario.AudioProgress)
        show { AudioScreen(playing) }
        compose.onNodeWithTag(AudioTags.PROGRESS).assertExists()
        compose.onNodeWithText("1:24").assertExists()
        compose.onNodeWithText("3:41").assertExists()
        compose.onNodeWithTag(AudioTags.PAUSED).assertDoesNotExist()
    }

    @Test
    fun `audio paused shows Paused and keeps the progress`() {
        show { AudioScreen(StreamFixtures.audio(scenario = FakeScenario.AudioPaused)) }
        compose.onNodeWithTag(AudioTags.PAUSED).assertExists()
        compose.onNodeWithText("Paused").assertExists()
        compose.onNodeWithTag(AudioTags.PROGRESS).assertExists()
    }

    @Test
    fun `audio paused without progress still says Paused`() {
        show { AudioScreen(StreamFixtures.audio().copy(paused = true)) }
        compose.onNodeWithTag(AudioTags.PAUSED).assertExists()
        compose.onNodeWithTag(AudioTags.PROGRESS).assertDoesNotExist()
    }

    @Test
    fun `track times read as minutes and seconds`() {
        assertEquals("0:00", trackTime(-1))
        assertEquals("0:00", trackTime(999))
        assertEquals("1:24", trackTime(84_000))
        assertEquals("59:59", trackTime(3_599_000))
        assertEquals("1:00:00", trackTime(3_600_000))
    }

    // ---- The stream layer on the fake engine -------------------------------------------------------------

    @Test
    fun `the layer follows the engine and Allow reaches decide`() {
        val engine = FakeEngine(FakeScenario.Ask)
        val clock = ManualClock()
        show {
            val state by engine.state.collectAsState()
            StreamLayer(
                Reducers.stream(state, StreamFixtures.settings, StreamFixtures.app),
                clock,
                StreamCallbacks(onDecide = engine::decide),
            )
        }
        compose.onNodeWithTag(AskTags.ALLOW).assertIsFocused()
        press(Key.DirectionCenter)
        assertEquals(FakeEngine.Call.Decide(FakeFixtures.ASK_REQUEST_ID, true), engine.calls.last())
        assertTrue(engine.state.value is ReceiverState.Mirroring)
        engine.simulateConnectionLost()
        compose.waitForIdle()
        compose.onNodeWithText("Connection lost").assertExists()
        compose.onNodeWithTag(LostTags.HOME).assertIsFocused()
    }

    // Audit (low): ClientName.display turns a name with nothing that shows (line feeds, zero-width characters)
    // into "", and says the screens then call the client "a device". Only No picture does: Ask, the one dialog
    // where the viewer admits a client, reads "Allow ?", and Connection lost and Audio drop the name the same way,
    // so a hostile client hides who it is exactly where the viewer decides.
    @Test
    fun `a client whose name cleans to nothing is not shown as a blank in ask`() {
        show { AskOverlay(StreamFixtures.ask().copy(clientName = ""), StreamReducers.ASK_TIMEOUT_S, onDecide = { _, _ -> }) }
        compose.onNodeWithText("Allow ?").assertDoesNotExist()
    }

    @Test
    fun `a client whose name cleans to nothing is not shown as a blank in connection lost`() {
        show { ConnectionLostScreen(StreamFixtures.lost().copy(clientName = ""), StreamReducers.LOST_RETURN_S, onBackHome = {}) }
        compose.onNodeWithText(" stopped sending. Mirror again from the device to pick up where you left off.").assertDoesNotExist()
    }

    @Test
    fun `a client whose name cleans to nothing is not shown as a blank in audio`() {
        show { AudioScreen(StreamFixtures.audio().copy(clientName = "")) }
        compose.onNodeWithText("AirPlay audio · from ").assertDoesNotExist()
    }

    @Test
    fun `a client whose name cleans to nothing is called this device or the device`() {
        var screen by mutableStateOf(0)
        show {
            when (screen) {
                0 -> AskOverlay(StreamFixtures.ask().copy(clientName = ""), StreamReducers.ASK_TIMEOUT_S, onDecide = { _, _ -> })
                1 -> ConnectionLostScreen(StreamFixtures.lost().copy(clientName = ""), StreamReducers.LOST_RETURN_S, onBackHome = {})
                else -> AudioScreen(StreamFixtures.audio().copy(clientName = ""))
            }
        }
        compose.onNodeWithText("Allow this device?").assertExists()
        screen = 1
        compose.onNodeWithText("The device stopped sending. Mirror again from the device to pick up where you left off.").assertExists()
        screen = 2
        compose.onNodeWithText("AirPlay audio").assertExists()
    }

    @Test
    fun `a client's name is isolated in its sentence, so a right-to-left name cannot reorder it`() {
        val hebrew = "\u05DE\u05D7\u05E9\u05D1"
        var screen by mutableStateOf(0)
        show {
            when (screen) {
                0 -> AskOverlay(StreamFixtures.ask().copy(clientName = hebrew), StreamReducers.ASK_TIMEOUT_S, onDecide = { _, _ -> })
                1 -> ConnectionLostScreen(StreamFixtures.lost().copy(clientName = hebrew), StreamReducers.LOST_RETURN_S, onBackHome = {})
                2 -> AudioScreen(StreamFixtures.audio().copy(clientName = hebrew))
                else -> NoPictureCard(NoPictureUiState(hebrew), onRestart = {}, onDismiss = {})
            }
        }
        val isolated = "\u2068$hebrew\u2069"
        compose.onNodeWithText("Allow $isolated?").assertExists()
        screen = 1
        compose.onNodeWithText("$isolated stopped sending. Mirror again from the device to pick up where you left off.").assertExists()
        screen = 2
        compose.onNodeWithText("AirPlay audio · from $isolated").assertExists()
        screen = 3
        compose.onNodeWithText("$isolated is connected", substring = true).assertExists()
    }

    @Test
    fun `home's hint isolates the receiver's name, so a right-to-left name cannot reorder it`() {
        val hebrew = "\u05E1\u05DC\u05D5\u05DF \u05D2\u05D3\u05D5\u05DC"
        show { HomeScreen(StreamFixtures.homeNamed(hebrew), onSettings = {}) }
        val isolated = "\u2068${hebrew.replace(' ', '\u00A0')}\u2069"
        compose.onNodeWithText("On your iPhone, iPad or Mac, open Screen Mirroring and pick $isolated.").assertExists()
    }
}
