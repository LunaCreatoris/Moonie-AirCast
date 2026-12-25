package fr.lunacreatoris.moonie.aircast.mirror

import androidx.activity.ComponentActivity
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.pressKey
import androidx.test.platform.app.InstrumentationRegistry
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.ui.AppInfo
import fr.lunacreatoris.moonie.aircast.core.ui.NoPictureReducers.NO_PICTURE_AFTER_MS
import fr.lunacreatoris.moonie.aircast.core.ui.PlatformDiagnostics
import fr.lunacreatoris.moonie.aircast.engine.ConfigFactory
import fr.lunacreatoris.moonie.aircast.engine.RealEngine
import fr.lunacreatoris.moonie.aircast.nativebridge.NativeConstants
import fr.lunacreatoris.moonie.aircast.testing.FakeAdvertiser
import fr.lunacreatoris.moonie.aircast.testing.FakeEnvironment
import fr.lunacreatoris.moonie.aircast.testing.FakeNativeApi
import fr.lunacreatoris.moonie.aircast.testing.ManualEngineThread
import fr.lunacreatoris.moonie.aircast.testing.RegisterActivity
import fr.lunacreatoris.moonie.aircast.ui.nav.Destination
import fr.lunacreatoris.moonie.aircast.ui.nav.Navigator
import fr.lunacreatoris.moonie.aircast.ui.screens.controls.QuickMenuItem
import fr.lunacreatoris.moonie.aircast.ui.screens.controls.QuickMenuTags
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.NO_PICTURE_POLL_MS
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.NoPictureTags
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.runBlocking
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.RuleChain
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import kotlin.test.assertEquals
import kotlin.test.assertTrue

/**
 * The "No picture yet" card and Restart, in the whole app on the real engine over a fake native library: the
 * card comes when a connected client's picture does not, goes with the first frame, and Restart stops and starts
 * the receiver with nothing stored lost.
 */
@RunWith(RobolectricTestRunner::class)
class ReceiverAppNoPictureTest {
    private val compose = createAndroidComposeRule<ComponentActivity>()

    @get:Rule
    val rules: RuleChain = RuleChain.outerRule(RegisterActivity(ComponentActivity::class.java)).around(compose)

    private val native = FakeNativeApi()
    private val thread = ManualEngineThread()
    private val engine = RealEngine(native, "/data/files", FakeAdvertiser(), FakeEnvironment(), thread)
    private val stored = ReceiverSettings(customName = "Den", access = AccessMode.OPEN, avOffsetMs = 40)
    private val settings = InMemorySettingsRepository(stored)
    private val clock = ManualClock()
    private val navigator = Navigator()
    private val deviceId = DeviceId("02:11:22:33:44:55")
    private val tvName = MutableStateFlow("Living room TV")

    private fun config(settings: ReceiverSettings) = ConfigFactory.from(settings, deviceId, 1920, 1080, tvName.value)

    @Before
    fun keyMode() = InstrumentationRegistry.getInstrumentation().setInTouchMode(false)

    private fun show() {
        runBlocking { engine.start(config(stored)) }
        val deps =
            ReceiverAppDeps(
                engine = engine,
                settings = settings,
                toConfig = ::config,
                app = AppInfo("0.1.0", "arm64-v8a"),
                tvName = tvName,
                clock = clock,
                platform = { PlatformDiagnostics() },
            )
        compose.setContent { ReceiverApp(deps, navigator) }
        compose.waitForIdle()
    }

    private fun send(
        type: EventType,
        session: Int = 3,
        i0: Int = 0,
        i1: Int = 0,
        s0: String = "",
        s1: String = "",
    ) {
        compose.runOnIdle { native.listener!!.onEvent(type.code, session, i0, i1, s0, s1) }
        compose.waitForIdle()
    }

    /** Moves the virtual clock on by [ms], then lets the card's poll read it. */
    private fun waitMs(ms: Long) {
        clock.advanceMs(ms)
        compose.mainClock.advanceTimeBy(NO_PICTURE_POLL_MS * 3)
        compose.waitForIdle()
    }

    private fun press(key: Key) {
        compose.onRoot().performKeyInput { pressKey(key) }
        compose.waitForIdle()
    }

    private fun card() = compose.onNodeWithTag(NoPictureTags.CARD)

    private fun connectAndConfigure() {
        send(EventType.CLIENT_CONNECTED, s0 = "MacBook Pro", s1 = "Mac15,7")
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)
    }

    /** One stats reading on the engine thread, with [fps] measured. */
    private fun statsRead(fps: Double) {
        val values = LongArray(NativeConstants.VIDEO_STATS_COUNT)
        values[NativeConstants.STAT_FPS_X100] = (fps * 100).toLong()
        native.videoStatsValues = values
        compose.runOnIdle { thread.advance(RealEngine.STATS_PERIOD_MS) }
        compose.waitForIdle()
    }

    @Test
    fun `a stream with no frame gets the card after the delay, with Restart focused`() {
        show()
        connectAndConfigure()
        waitMs(NO_PICTURE_AFTER_MS - 1_000)
        card().assertDoesNotExist()
        waitMs(1_000)
        card().assertExists()
        compose.onNodeWithText("No picture yet").assertExists()
        val body =
            "\u2068MacBook Pro\u2069 is connected, but no picture has come through. Restart the receiver: " +
                "the device reconnects and sends a fresh picture."
        compose.onNodeWithText(body).assertExists()
        compose.onNodeWithTag(NoPictureTags.RESTART).assertIsFocused()
    }

    @Test
    fun `the first frame hides the card`() {
        show()
        connectAndConfigure()
        statsRead(0.0)
        waitMs(NO_PICTURE_AFTER_MS)
        card().assertExists()
        statsRead(30.0)
        card().assertDoesNotExist()
        waitMs(60_000)
        card().assertDoesNotExist()
    }

    @Test
    fun `a frame in time means no card at all`() {
        show()
        connectAndConfigure()
        statsRead(59.9)
        waitMs(NO_PICTURE_AFTER_MS * 2)
        card().assertDoesNotExist()
    }

    @Test
    fun `Restart stops and starts the receiver, back on Home, with the settings kept`() {
        show()
        connectAndConfigure()
        waitMs(NO_PICTURE_AFTER_MS)
        native.calls.clear()
        press(Key.DirectionCenter)
        thread.advance(0)
        compose.waitForIdle()
        assertEquals(listOf("stop(42)", "start(42)"), native.calls)
        card().assertDoesNotExist()
        assertEquals(ReceiverState.Idle("Den", "192.0.2.20"), engine.state.value)
        compose.onNodeWithText("Ready to receive").assertExists()
        assertEquals(stored, settings.settings.value)
        // The client comes back on its own: a fresh session gets a fresh wait.
        send(EventType.CLIENT_CONNECTED, session = 4, s0 = "MacBook Pro")
        waitMs(NO_PICTURE_AFTER_MS - 1)
        card().assertDoesNotExist()
    }

    @Test
    fun `Back closes the card for the session, and the stream's controls take the remote again`() {
        show()
        connectAndConfigure()
        waitMs(NO_PICTURE_AFTER_MS)
        compose.runOnUiThread { compose.activity.onBackPressedDispatcher.onBackPressed() }
        compose.waitForIdle()
        card().assertDoesNotExist()
        waitMs(60_000)
        card().assertDoesNotExist()
        assertTrue(native.calls.none { it == "stop(42)" }, "Back restarts nothing")
        press(Key.DirectionCenter)
        compose.onNodeWithTag(QuickMenuTags.item(QuickMenuItem.Disconnect)).assertIsFocused()
    }

    @Test
    fun `the Back button closes the card too`() {
        show()
        connectAndConfigure()
        waitMs(NO_PICTURE_AFTER_MS)
        compose.onNodeWithTag(NoPictureTags.BACK).performClick()
        compose.waitForIdle()
        card().assertDoesNotExist()
    }

    @Test
    fun `an admitted client that never streams gets the card over Home`() {
        show()
        send(EventType.CLIENT_CONNECTED, s0 = "MacBook Pro")
        waitMs(NO_PICTURE_AFTER_MS)
        card().assertExists()
        compose.onNodeWithText("Ready to receive").assertExists()
    }

    @Test
    fun `no card without a session, nor over a prompt`() {
        show()
        waitMs(60_000)
        card().assertDoesNotExist()
        send(EventType.CLIENT_CONNECTED, session = 5, s0 = "MacBook Pro")
        send(EventType.PIN_SHOWN, session = 5, i0 = 427, s0 = "MacBook Pro")
        waitMs(NO_PICTURE_AFTER_MS * 3)
        card().assertDoesNotExist()
        compose.onNodeWithText("A device wants to connect").assertExists()
    }

    @Test
    fun `no card over a settings page`() {
        show()
        compose.runOnIdle { navigator.open(Destination.Settings()) }
        send(EventType.CLIENT_CONNECTED, s0 = "MacBook Pro")
        waitMs(NO_PICTURE_AFTER_MS)
        card().assertDoesNotExist()
    }

    @Test
    fun `the quick menu's Restart restarts the receiver too`() {
        show()
        connectAndConfigure()
        statsRead(60.0)
        press(Key.DirectionCenter)
        press(Key.DirectionRight)
        compose.onNodeWithTag(QuickMenuTags.item(QuickMenuItem.Restart)).assertIsFocused()
        native.calls.clear()
        press(Key.DirectionCenter)
        thread.advance(0)
        compose.waitForIdle()
        assertEquals(listOf("stop(42)", "start(42)"), native.calls)
        compose.onNodeWithTag(QuickMenuTags.BAR).assertDoesNotExist()
        compose.onNodeWithText("Ready to receive").assertExists()
    }
}
