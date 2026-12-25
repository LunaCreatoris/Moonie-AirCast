package fr.lunacreatoris.moonie.aircast.mirror

import android.view.KeyEvent
import androidx.activity.ComponentActivity
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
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
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.RuleChain
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import kotlin.test.assertEquals

/**
 * Breaker round 4 on the round 3 process-scoped [StreamSession] (fed by the process, the activity and the
 * composition), in the whole app on the real engine over a fake native library. Every test here reproduces a hole:
 * it fails on the code as it stands and describes what should happen.
 *
 * Round 4 found no double count from the three feeders seeing the same states in order, no unmute from the
 * snapshotFlow write-back on its own (takeUnmute holds once per session), and no stale session after an idle().
 */
@RunWith(RobolectricTestRunner::class)
class Break4ReceiverAppSessionTest {
    private val compose = createAndroidComposeRule<ComponentActivity>()

    @get:Rule
    val rules: RuleChain = RuleChain.outerRule(RegisterActivity(ComponentActivity::class.java)).around(compose)

    private val native = FakeNativeApi()
    private val thread = ManualEngineThread()
    private val engine = RealEngine(native, "/data/files", FakeAdvertiser(), FakeEnvironment(), thread)

    // Open access: no PIN and no question, so no client ever gets a device id (only pairing and Ask set one).
    private val stored = ReceiverSettings(customName = "Den", access = AccessMode.OPEN)
    private val settings = InMemorySettingsRepository(stored)
    private val clock = ManualClock()
    private val navigator = Navigator()
    private val deviceId = DeviceId("02:11:22:33:44:55")
    private val tvName = MutableStateFlow("Living room TV")
    private val session = StreamSession()

    // The process's own feeder, as AppGraph.streamSession makes it.
    private var feeder: CoroutineScope? = null

    private fun config(settings: ReceiverSettings) = ConfigFactory.from(settings, deviceId, 1920, 1080, tvName.value)

    @Before
    fun keyMode() = InstrumentationRegistry.getInstrumentation().setInTouchMode(false)

    @After
    fun stopFeeder() {
        feeder?.cancel()
    }

    // Shows the app on [session], fed by the process on [feedOn] as AppGraph does.
    private fun show(feedOn: CoroutineDispatcher) {
        runBlocking { engine.start(config(stored)) }
        compose.runOnIdle {
            feeder =
                CoroutineScope(SupervisorJob() + feedOn).also { scope ->
                    scope.launch { engine.state.collect { session.observe(it) } }
                }
        }
        val deps =
            ReceiverAppDeps(
                engine = engine,
                settings = settings,
                toConfig = ::config,
                app = AppInfo("0.1.0", "arm64-v8a"),
                tvName = tvName,
                clock = clock,
                platform = { PlatformDiagnostics() },
                session = session,
            )
        compose.setContent { ReceiverApp(deps, navigator) }
        compose.waitForIdle()
    }

    private fun event(
        type: EventType,
        session: Int,
        i0: Int = 0,
        i1: Int = 0,
        s0: String = "",
        s1: String = "",
    ) = native.listener!!.onEvent(type.code, session, i0, i1, s0, s1)

    private fun send(
        type: EventType,
        session: Int,
        i0: Int = 0,
        i1: Int = 0,
        s0: String = "",
        s1: String = "",
    ) {
        compose.runOnIdle { event(type, session, i0, i1, s0, s1) }
        compose.waitForIdle()
    }

    private fun press(key: Key) {
        compose.onRoot().performKeyInput { pressKey(key) }
        compose.waitForIdle()
    }

    private val fullHd = (1920 shl 16) or 1080

    // A client mirrors on [session], with a frame measured (so no "No picture yet" card takes the remote).
    private fun mirror(
        session: Int,
        name: String,
    ) {
        send(EventType.CLIENT_CONNECTED, session, s0 = name, s1 = "iPhone15,2")
        send(EventType.VIDEO_CONFIGURED, session, i0 = VideoCodec.H264.nativeValue, i1 = fullHd)
        val values = LongArray(NativeConstants.VIDEO_STATS_COUNT)
        values[NativeConstants.STAT_FPS_X100] = 6000
        native.videoStatsValues = values
        compose.runOnIdle { thread.advance(RealEngine.STATS_PERIOD_MS) }
        compose.waitForIdle()
    }

    // Opens the quick menu and moves to Mute.
    private fun focusMute() {
        press(Key.DirectionCenter)
        repeat(3) { press(Key.DirectionRight) }
        compose.onNodeWithTag(QuickMenuTags.item(QuickMenuItem.Mute)).assertIsFocused()
    }

    private fun pressMute() {
        focusMute()
        press(Key.DirectionCenter)
    }

    private fun lastMute(): String? {
        compose.runOnIdle { thread.advance(0) }
        return native.calls.lastOrNull { it.startsWith("setMuted") }
    }

    // Hole (low): a session is told apart by the streaming ClientInfo only, read from a conflated StateFlow. The
    // engine publishes from native threads and every feeder (AppGraph, MirrorActivity, collectAsState) resumes on
    // the main thread later, so a takeover whose CONN_CLOSED and VIDEO_CONFIGURED land within one main-thread turn
    // is seen as Mirroring(A) then Mirroring(B), never the Idle between them. In Open access no client gets a
    // device id, so two phones with the default name of the same model ("iPhone", "iPhone15,2") have equal
    // ClientInfo and equal states: the StateFlow does not even change. The newcomer's stream then inherits the
    // previous client's mute (no takeUnmute, the native engine keeps its mute). A new client should start
    // unmuted; the engine's session number (or its ConnectionClosed / VideoStopped events, which are not
    // conflated) tells the two apart. The non-immediate Main dispatcher stands for a resumption posted from the
    // native thread.
    @Test
    fun `break4 another phone with the same name taking over starts unmuted`() {
        show(Dispatchers.Main)
        mirror(3, "iPhone")
        pressMute()
        assertEquals("setMuted(true)", lastMute())
        // The takeover, as the native thread delivers it: all three before the main thread runs again.
        compose.runOnIdle {
            event(EventType.CONN_CLOSED, 3)
            event(EventType.CLIENT_CONNECTED, 4, s0 = "iPhone", s1 = "iPhone15,2")
            event(EventType.VIDEO_CONFIGURED, 4, i0 = VideoCodec.H264.nativeValue, i1 = fullHd)
        }
        compose.waitForIdle()
        assertEquals("setMuted(false)", lastMute(), "another device's stream must not inherit the mute")
    }

    // Hole (low): the same root cause for one client. It stops mirroring and starts again on the same connection
    // (VIDEO_STOPPED MIRROR_STOPPED, then VIDEO_CONFIGURED) faster than the main thread turns: the Idle between is
    // conflated away and the stream that starts again is taken for the old session, still muted. The session doc
    // says a new session starts "each time a client starts streaming from no stream".
    @Test
    fun `break4 the same client starting again after a stop starts unmuted`() {
        show(Dispatchers.Main)
        mirror(3, "iPhone")
        pressMute()
        assertEquals("setMuted(true)", lastMute())
        compose.runOnIdle {
            event(EventType.VIDEO_STOPPED, 3, i0 = StopReason.MIRROR_STOPPED.code)
            event(EventType.VIDEO_CONFIGURED, 3, i0 = VideoCodec.H264.nativeValue, i1 = fullHd)
        }
        compose.waitForIdle()
        assertEquals("setMuted(false)", lastMute(), "a stream started again from no stream is a new session")
    }

    // Hole (low): the snapshotFlow write-back of the old session's controls can land in the new session. Mute is
    // pressed (controls.muted = true, applied at the next frame) in the same main-thread turn as a takeover by
    // another client; the process feeder (Main.immediate, as in AppGraph and MirrorActivity) starts the new
    // session first (muted = false), then the old key's LaunchedEffect, not yet disposed, collects the old
    // controls' true and writes it into the new session. The new controls are made muted ("Unmute" in the menu)
    // while takeUnmute sends setMuted(false): the sound plays under a menu that says it is muted. The write-back
    // should only ever write into the session its controls belong to.
    @Test
    fun `break4 a mute pressed as another client takes over stays out of the new session`() {
        show(Dispatchers.Main.immediate)
        mirror(3, "MacBook Pro")
        focusMute()
        compose.runOnIdle {
            val view = compose.activity.window.decorView
            view.dispatchKeyEvent(KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_CENTER))
            view.dispatchKeyEvent(KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_DPAD_CENTER))
            event(EventType.CONN_CLOSED, 3)
            event(EventType.CLIENT_CONNECTED, 4, s0 = "iPad", s1 = "iPad13,1")
            event(EventType.VIDEO_CONFIGURED, 4, i0 = VideoCodec.H264.nativeValue, i1 = fullHd)
        }
        compose.waitForIdle()
        val engineMute = lastMute()
        assertEquals(
            engineMute == "setMuted(true)",
            session.muted,
            "the session's mute (and so the menu) must match the engine's: engine $engineMute, session ${session.muted}",
        )
    }
}
