package fr.lunacreatoris.moonie.aircast.mirror

import androidx.activity.ComponentActivity
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.pressKey
import androidx.test.platform.app.InstrumentationRegistry
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.ui.AppInfo
import fr.lunacreatoris.moonie.aircast.core.ui.PlatformDiagnostics
import fr.lunacreatoris.moonie.aircast.engine.ConfigFactory
import fr.lunacreatoris.moonie.aircast.engine.RealEngine
import fr.lunacreatoris.moonie.aircast.nativebridge.NativeConstants
import fr.lunacreatoris.moonie.aircast.testing.FakeAdvertiser
import fr.lunacreatoris.moonie.aircast.testing.FakeEnvironment
import fr.lunacreatoris.moonie.aircast.testing.FakeNativeApi
import fr.lunacreatoris.moonie.aircast.testing.ManualEngineThread
import fr.lunacreatoris.moonie.aircast.testing.RegisterActivity
import fr.lunacreatoris.moonie.aircast.ui.nav.Navigator
import fr.lunacreatoris.moonie.aircast.ui.screens.controls.QuickMenuItem
import fr.lunacreatoris.moonie.aircast.ui.screens.controls.QuickMenuTags
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.runBlocking
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.RuleChain
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import kotlin.test.assertEquals

/**
 * Breaker round 2 on the mute wiring, in the whole app on the real engine over a fake native library. Every test
 * here reproduces a hole: it fails on the code as it stands and describes what should happen.
 *
 * The hole: the quick menu's mute lives in the controls state, one per stream ("a new stream starts unmuted"),
 * but the native engine keeps its mute for the next session too (ac_engine.c ac_set_muted: "kept for the next
 * session too"), across a stop and start as well, and nothing tells it to unmute when a new stream's controls
 * start unmuted. The next stream is silent while its menu offers "Mute".
 */
@RunWith(RobolectricTestRunner::class)
class Break2ReceiverAppMuteTest {
    private val compose = createAndroidComposeRule<ComponentActivity>()

    @get:Rule
    val rules: RuleChain = RuleChain.outerRule(RegisterActivity(ComponentActivity::class.java)).around(compose)

    private val native = FakeNativeApi()
    private val thread = ManualEngineThread()
    private val engine = RealEngine(native, "/data/files", FakeAdvertiser(), FakeEnvironment(), thread)
    private val stored = ReceiverSettings(customName = "Den", access = AccessMode.OPEN)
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
        session: Int,
        i0: Int = 0,
        i1: Int = 0,
        s0: String = "",
        s1: String = "",
    ) {
        compose.runOnIdle { native.listener!!.onEvent(type.code, session, i0, i1, s0, s1) }
        compose.waitForIdle()
    }

    private fun press(key: Key) {
        compose.onRoot().performKeyInput { pressKey(key) }
        compose.waitForIdle()
    }

    // A client mirrors on [session], with a frame measured (so no "No picture yet" card takes the remote).
    private fun mirror(
        session: Int,
        name: String,
    ) {
        send(EventType.CLIENT_CONNECTED, session, s0 = name, s1 = "Mac15,7")
        send(EventType.VIDEO_CONFIGURED, session, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)
        val values = LongArray(NativeConstants.VIDEO_STATS_COUNT)
        values[NativeConstants.STAT_FPS_X100] = 6000
        native.videoStatsValues = values
        compose.runOnIdle { thread.advance(RealEngine.STATS_PERIOD_MS) }
        compose.waitForIdle()
    }

    // Opens the quick menu and presses Mute.
    private fun pressMute() {
        press(Key.DirectionCenter)
        repeat(3) { press(Key.DirectionRight) }
        compose.onNodeWithTag(QuickMenuTags.item(QuickMenuItem.Mute)).assertIsFocused()
        press(Key.DirectionCenter)
    }

    private fun lastMute(): String? = native.calls.lastOrNull { it.startsWith("setMuted") }

    @Test
    fun `break2 the next client's stream starts unmuted on the engine too`() {
        show()
        mirror(3, "MacBook Pro")
        pressMute()
        assertEquals("setMuted(true)", lastMute())
        send(EventType.VIDEO_STOPPED, 3, i0 = StopReason.MIRROR_STOPPED.code)
        send(EventType.CONN_CLOSED, 3)
        mirror(4, "iPad")
        press(Key.DirectionCenter)
        compose.onNodeWithText("Mute").assertExists() // the new stream's menu says it is not muted
        assertEquals("setMuted(false)", lastMute(), "the engine must not stay muted under a menu that says unmuted")
    }

    @Test
    fun `break2 a stream after Restart starts unmuted on the engine too`() {
        show()
        mirror(3, "MacBook Pro")
        pressMute()
        assertEquals("setMuted(true)", lastMute())
        // The menu is still open on Mute: two steps left is Restart.
        repeat(2) { press(Key.DirectionLeft) }
        compose.onNodeWithTag(QuickMenuTags.item(QuickMenuItem.Restart)).assertIsFocused()
        press(Key.DirectionCenter)
        compose.runOnIdle { thread.advance(0) }
        compose.waitForIdle()
        mirror(4, "MacBook Pro")
        press(Key.DirectionCenter)
        compose.onNodeWithText("Mute").assertExists()
        assertEquals("setMuted(false)", lastMute(), "after Restart the engine must not stay muted")
    }
}
