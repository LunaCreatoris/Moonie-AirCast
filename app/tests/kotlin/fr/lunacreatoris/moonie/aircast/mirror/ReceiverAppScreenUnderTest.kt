package fr.lunacreatoris.moonie.aircast.mirror

import androidx.activity.ComponentActivity
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.ui.AppInfo
import fr.lunacreatoris.moonie.aircast.core.ui.PlatformDiagnostics
import fr.lunacreatoris.moonie.aircast.engine.ConfigFactory
import fr.lunacreatoris.moonie.aircast.engine.RealEngine
import fr.lunacreatoris.moonie.aircast.testing.FakeAdvertiser
import fr.lunacreatoris.moonie.aircast.testing.FakeEnvironment
import fr.lunacreatoris.moonie.aircast.testing.FakeNativeApi
import fr.lunacreatoris.moonie.aircast.testing.ManualEngineThread
import fr.lunacreatoris.moonie.aircast.testing.RegisterActivity
import fr.lunacreatoris.moonie.aircast.ui.nav.Navigator
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.runBlocking
import org.junit.Rule
import org.junit.Test
import org.junit.rules.RuleChain
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import kotlin.test.assertIs

/**
 * The composition feeds the real engine's screen under its prompt to the stream session on its own (no process
 * feeder here), so a stream that ends under a kept PIN is no longer drawn under the code.
 */
@RunWith(RobolectricTestRunner::class)
class ReceiverAppScreenUnderTest {
    private val compose = createAndroidComposeRule<ComponentActivity>()

    @get:Rule
    val rules: RuleChain = RuleChain.outerRule(RegisterActivity(ComponentActivity::class.java)).around(compose)

    private val native = FakeNativeApi()
    private val thread = ManualEngineThread()
    private val engine = RealEngine(native, "/data/files", FakeAdvertiser(), FakeEnvironment(), thread)
    private val stored = ReceiverSettings(customName = "Den", access = AccessMode.PIN)
    private val deviceId = DeviceId("02:11:22:33:44:55")
    private val tvName = MutableStateFlow("Living room TV")
    private val session = StreamSession()

    private fun config(settings: ReceiverSettings) = ConfigFactory.from(settings, deviceId, 1920, 1080, tvName.value)

    private fun send(
        type: EventType,
        i0: Int = 0,
        i1: Int = 0,
        s0: String = "",
    ) {
        compose.runOnIdle { native.listener!!.onEvent(type.code, 2, i0, i1, s0, "") }
        compose.waitForIdle()
    }

    @Test
    fun `the composition sees the stream end under a kept PIN`() {
        runBlocking { engine.start(config(stored)) }
        val deps =
            ReceiverAppDeps(
                engine = engine,
                settings = InMemorySettingsRepository(stored),
                toConfig = ::config,
                app = AppInfo("0.1.0", "arm64-v8a"),
                tvName = tvName,
                clock = ManualClock(),
                platform = { PlatformDiagnostics() },
                session = session,
            )
        compose.setContent { ReceiverApp(deps, Navigator()) }
        compose.waitForIdle()

        send(EventType.CLIENT_CONNECTED, s0 = "Phone")
        send(EventType.VIDEO_CONFIGURED, i0 = VideoCodec.H264.nativeValue, i1 = (1920 shl 16) or 1080)
        send(EventType.PIN_SHOWN, i0 = 1234, s0 = "Mac")
        compose.runOnIdle { assertIs<ReceiverState.Mirroring>(session.under) }
        send(EventType.VIDEO_STOPPED, i0 = StopReason.CONN_DESTROY.code)
        send(EventType.CONN_CLOSED)
        compose.runOnIdle {
            assertIs<ReceiverState.PinShown>(engine.state.value)
            assertIs<ReceiverState.ConnectionLost>(session.under, "the phone left: the code shows over the loss")
        }
    }
}
