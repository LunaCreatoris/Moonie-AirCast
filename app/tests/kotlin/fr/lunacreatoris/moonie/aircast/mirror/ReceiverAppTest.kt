package fr.lunacreatoris.moonie.aircast.mirror

import androidx.activity.ComponentActivity
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.pressKey
import androidx.compose.ui.test.requestFocus
import androidx.test.platform.app.InstrumentationRegistry
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.RejectReason
import fr.lunacreatoris.moonie.aircast.core.Resolution
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.ui.AppInfo
import fr.lunacreatoris.moonie.aircast.core.ui.PlatformDiagnostics
import fr.lunacreatoris.moonie.aircast.core.ui.SettingId
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection
import fr.lunacreatoris.moonie.aircast.engine.ConfigFactory
import fr.lunacreatoris.moonie.aircast.engine.RealEngine
import fr.lunacreatoris.moonie.aircast.testing.FakeAdvertiser
import fr.lunacreatoris.moonie.aircast.testing.FakeEnvironment
import fr.lunacreatoris.moonie.aircast.testing.FakeNativeApi
import fr.lunacreatoris.moonie.aircast.testing.ManualEngineThread
import fr.lunacreatoris.moonie.aircast.testing.RegisterActivity
import fr.lunacreatoris.moonie.aircast.ui.components.EditTags
import fr.lunacreatoris.moonie.aircast.ui.nav.Destination
import fr.lunacreatoris.moonie.aircast.ui.nav.Navigator
import fr.lunacreatoris.moonie.aircast.ui.screens.settings.RenameTags
import fr.lunacreatoris.moonie.aircast.ui.screens.settings.SettingsTags
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.AudioTags
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.PinTags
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
 * The whole app on the real engine over a fake native library: every destination is reachable and Back comes
 * home, the overlays follow the native events, and the stream callbacks reach the engine.
 */
@RunWith(RobolectricTestRunner::class)
class ReceiverAppTest {
    // The app's manifest does not declare the test host activity (ui-test-manifest only reaches library
    // tests), so it is registered with Robolectric's package manager before the compose rule starts it.
    private val compose = createAndroidComposeRule<ComponentActivity>()

    @get:Rule
    val rules: RuleChain = RuleChain.outerRule(RegisterActivity(ComponentActivity::class.java)).around(compose)

    private val native = FakeNativeApi()
    private val thread = ManualEngineThread()
    private val engine = RealEngine(native, "/data/files", FakeAdvertiser(), FakeEnvironment(), thread)
    private val settings = InMemorySettingsRepository(ReceiverSettings(customName = "Den"))
    private val clock = ManualClock()
    private val navigator = Navigator()
    private val deviceId = DeviceId("02:11:22:33:44:55")
    private val tvName = MutableStateFlow(TV_NAME)

    @Before
    fun keyMode() = InstrumentationRegistry.getInstrumentation().setInTouchMode(false)

    private fun show() {
        runBlocking { engine.start(ConfigFactory.from(ReceiverSettings(customName = "Den"), deviceId, 1920, 1080, TV_NAME)) }
        val deps =
            ReceiverAppDeps(
                engine = engine,
                settings = settings,
                toConfig = { ConfigFactory.from(it, deviceId, 1920, 1080, tvName.value) },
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

    private fun back() {
        compose.runOnUiThread { compose.activity.onBackPressedDispatcher.onBackPressed() }
        compose.waitForIdle()
    }

    private fun open(destination: Destination) {
        compose.runOnIdle { navigator.open(destination) }
        compose.waitForIdle()
    }

    private fun text(value: String) = compose.onNodeWithText(value)

    private fun press(key: Key) {
        compose.onRoot().performKeyInput { pressKey(key) }
        compose.waitForIdle()
    }

    @Test
    fun `home shows first, and its Settings button opens settings, Back comes home`() {
        show()
        text("Ready to receive").assertExists()
        text("Settings").performClick()
        compose.waitForIdle()
        assertEquals(Destination.Settings(), navigator.current)
        text("Video & audio").assertExists()
        back()
        assertEquals(Destination.Home, navigator.current)
        text("Ready to receive").assertExists()
    }

    @Test
    fun `every settings and info destination is reachable, and Back goes back to Settings`() {
        show()
        open(Destination.Settings(SettingsSection.About))
        val titles =
            listOf(
                Destination.Rename to "Name in AirPlay",
                Destination.PairedDevices to "Paired devices",
                Destination.ResetConfirm to "Reset Moonie AirCast?",
                Destination.Diagnostics to "Discovery",
                Destination.Source to "Source code",
                Destination.Licence to "Read the full text",
                Destination.Credits to "Credits",
            )
        for ((destination, title) in titles) {
            open(destination)
            assertEquals(destination, navigator.current)
            compose.onNodeWithTag(ReceiverAppTags.PAGES).assertExists()
            assertTrue(compose.onAllNodes(hasText(title)).fetchSemanticsNodes().isNotEmpty(), "$destination shows \"$title\"")
            back()
            assertEquals(Destination.Settings(SettingsSection.About), navigator.current, "Back from $destination")
        }
        back()
        assertEquals(Destination.Home, navigator.current)
    }

    @Test
    fun `a PIN shows over settings, and Cancel drops the client`() {
        show()
        open(Destination.Settings())
        send(EventType.CLIENT_CONNECTED, session = 5, s0 = "MacBook Pro")
        send(EventType.PIN_SHOWN, session = 5, i0 = 427, s0 = "MacBook Pro")
        text("A device wants to connect").assertExists()
        compose.onNodeWithTag(ReceiverAppTags.PAGES).assertExists()
        text("Cancel").performClick()
        compose.waitForIdle()
        text("A device wants to connect").assertDoesNotExist()
        assertEquals("disconnect(5)", native.calls.last())
    }

    @Test
    fun `an ask request shows its question and Allow answers it`() {
        runBlocking { settings.update { it.copy(access = AccessMode.ASK) } }
        show()
        send(EventType.ADMIT_REQUEST, i0 = 9, i1 = 12_000, s0 = "MacBook Pro", s1 = "aa:bb")
        text("Allow \u2068MacBook Pro\u2069?").assertExists()
        text("Allow").performClick()
        compose.waitForIdle()
        assertEquals("decide(9,true)", native.calls.last())
        text("Allow \u2068MacBook Pro\u2069?").assertDoesNotExist()
    }

    @Test
    fun `a braked pairing shows its card, and Close drops the client`() {
        show()
        send(EventType.CLIENT_CONNECTED, session = 6, s0 = "MacBook Pro")
        send(EventType.CLIENT_REJECTED, session = 6, i0 = RejectReason.WRONG_PIN.code, i1 = 1, s0 = "MacBook Pro")
        text("Too many wrong codes").assertExists()
        text("Close").performClick()
        compose.waitForIdle()
        text("Too many wrong codes").assertDoesNotExist()
        assertEquals("disconnect(6)", native.calls.last())
    }

    @Test
    fun `one wrong code shows no brake card, and the next request shows a new code with its warning`() {
        show()
        send(EventType.CLIENT_CONNECTED, session = 6, s0 = "MacBook Pro")
        send(EventType.PIN_SHOWN, session = 6, i0 = 1234, s0 = "MacBook Pro")
        send(EventType.PIN_CLEARED, session = 6)
        send(EventType.CLIENT_REJECTED, session = 6, i0 = RejectReason.WRONG_PIN.code, i1 = 0, s0 = "MacBook Pro")
        text("Too many wrong codes").assertDoesNotExist()
        send(EventType.PIN_SHOWN, session = 6, i0 = 5678, i1 = 1, s0 = "MacBook Pro")
        text("Too many wrong codes").assertDoesNotExist()
        compose.onNodeWithTag(PinTags.WRONG).assertExists()
    }

    @Test
    fun `mirroring brings home back, uncovers the picture, and a loss shows connection lost until Back to home`() {
        show()
        open(Destination.Settings())
        compose.onNodeWithTag(ReceiverAppTags.BLACK).assertExists()
        send(EventType.CLIENT_CONNECTED, s0 = "MacBook Pro")
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)
        assertEquals(Destination.Home, navigator.current)
        compose.onNodeWithTag(ReceiverAppTags.BLACK).assertDoesNotExist()
        compose.onNodeWithTag(ReceiverAppTags.PAGES).assertDoesNotExist()

        send(EventType.VIDEO_STOPPED, i0 = StopReason.WATCHDOG.code)
        compose.onNodeWithTag(ReceiverAppTags.BLACK).assertExists()
        text("Connection lost").assertExists()
        text("Back to home").performClick()
        compose.waitForIdle()
        text("Connection lost").assertDoesNotExist()
        text("Ready to receive").assertExists()
    }

    @Test
    fun `AirPlay music shows its track over the real engine`() {
        native.metadataValues = arrayOf("Night Drive", "The Band", "Late Hours")
        show()
        send(EventType.CLIENT_CONNECTED, s0 = "iPhone")
        send(EventType.AUDIO_STARTED, i0 = 1)
        send(EventType.AUDIO_METADATA, i0 = 1, s0 = "Night Drive", s1 = "The Band")
        send(EventType.AUDIO_PROGRESS, i0 = 84_000, i1 = 215_000)
        text("Night Drive").assertExists()
        compose.onNodeWithTag(AudioTags.PROGRESS).assertExists()
        send(EventType.AUDIO_PAUSED, i0 = 1)
        compose.onNodeWithTag(AudioTags.PAUSED).assertExists()
        send(EventType.AUDIO_STOPPED, i0 = StopReason.MIRROR_STOPPED.code)
        text("Ready to receive").assertExists()
    }

    @Test
    fun `a change made in settings is stored and reaches the engine`() {
        show()
        open(Destination.Settings(SettingsSection.Playback))
        // A cycle row changes in edit mode only: OK enters it, right steps the value, OK leaves it.
        compose.onNodeWithTag(SettingsTags.row(SettingId.Resolution)).requestFocus()
        compose.waitForIdle()
        press(Key.DirectionCenter)
        press(Key.DirectionRight)
        press(Key.DirectionCenter)
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        thread.advance(0)
        assertEquals(
            Resolution.R3840x2160,
            settings.settings.value.resolution,
        )
        assertTrue(native.calls.any { it.startsWith("reconfigure(Den,0,3840,2160") }, native.calls.toString())
    }

    @Test
    fun `without a custom name the Name row shows the TV's name, and follows a rename of the TV`() {
        runBlocking { settings.update { it.copy(customName = null) } }
        show()
        open(Destination.Settings())
        text(TV_NAME).assertExists()
        compose.runOnIdle { tvName.value = "Attic TV" }
        compose.waitForIdle()
        text("Attic TV").assertExists()
    }

    @Test
    fun `a PIN for a second client while one mirrors keeps the picture under it and gives the stream back`() {
        show()
        send(EventType.CLIENT_CONNECTED, s0 = "MacBook Pro")
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)
        send(EventType.PIN_SHOWN, i0 = 427, s0 = "iPad")
        text("A device wants to connect").assertExists()
        compose.onNodeWithTag(ReceiverAppTags.BLACK).assertDoesNotExist()
        text("Ready to receive").assertDoesNotExist()
        send(EventType.PIN_CLEARED)
        text("A device wants to connect").assertDoesNotExist()
        compose.onNodeWithTag(ReceiverAppTags.BLACK).assertDoesNotExist()
        text("Ready to receive").assertDoesNotExist()
    }

    @Test
    fun `an overlay that comes and goes gives the focus back where it was`() {
        show()
        open(Destination.Settings())
        open(Destination.Rename)
        compose.onNodeWithTag(RenameTags.FIELD).assertIsFocused()
        send(EventType.CLIENT_CONNECTED, session = 5, s0 = "MacBook Pro")
        send(EventType.PIN_SHOWN, session = 5, i0 = 427, s0 = "MacBook Pro")
        send(EventType.PIN_CLEARED, session = 5)
        compose.onNodeWithTag(RenameTags.FIELD).assertIsFocused()
    }

    private companion object {
        const val TV_NAME = "Living room TV"
    }
}
