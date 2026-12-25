package fr.lunacreatoris.moonie.aircast.mirror

import androidx.activity.ComponentActivity
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performTextReplacement
import androidx.test.platform.app.InstrumentationRegistry
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ui.AppInfo
import fr.lunacreatoris.moonie.aircast.core.ui.PlatformDiagnostics
import fr.lunacreatoris.moonie.aircast.engine.ConfigFactory
import fr.lunacreatoris.moonie.aircast.engine.RealEngine
import fr.lunacreatoris.moonie.aircast.testing.FakeAdvertiser
import fr.lunacreatoris.moonie.aircast.testing.FakeEnvironment
import fr.lunacreatoris.moonie.aircast.testing.FakeNativeApi
import fr.lunacreatoris.moonie.aircast.testing.ManualEngineThread
import fr.lunacreatoris.moonie.aircast.testing.RegisterActivity
import fr.lunacreatoris.moonie.aircast.ui.nav.Destination
import fr.lunacreatoris.moonie.aircast.ui.nav.Navigator
import fr.lunacreatoris.moonie.aircast.ui.screens.settings.RenameTags
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.runBlocking
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.RuleChain
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/** Breaker tests: overlays arriving while the user is in the middle of something. */
@RunWith(RobolectricTestRunner::class)
class BreakReceiverAppTest {
    private val compose = createAndroidComposeRule<ComponentActivity>()

    @get:Rule
    val rules: RuleChain = RuleChain.outerRule(RegisterActivity(ComponentActivity::class.java)).around(compose)

    private val native = FakeNativeApi()
    private val engine = RealEngine(native, "/data/files", FakeAdvertiser(), FakeEnvironment(), ManualEngineThread())
    private val settings = InMemorySettingsRepository(ReceiverSettings(customName = "Den"))
    private val navigator = Navigator()
    private val deviceId = DeviceId("02:11:22:33:44:55")

    @Before
    fun keyMode() = InstrumentationRegistry.getInstrumentation().setInTouchMode(false)

    private fun show() {
        runBlocking { engine.start(ConfigFactory.from(ReceiverSettings(customName = "Den"), deviceId, 1920, 1080, "TV")) }
        val deps =
            ReceiverAppDeps(
                engine = engine,
                settings = settings,
                toConfig = { ConfigFactory.from(it, deviceId, 1920, 1080, "TV") },
                app = AppInfo("0.1.0", "arm64-v8a"),
                tvName = MutableStateFlow("TV"),
                clock = ManualClock(),
                platform = { PlatformDiagnostics() },
            )
        compose.setContent { ReceiverApp(deps, navigator) }
        compose.waitForIdle()
    }

    private fun send(
        type: EventType,
        i0: Int = 0,
        s0: String = "",
    ) {
        compose.runOnIdle { native.listener!!.onEvent(type.code, 5, i0, 0, s0, "") }
        compose.waitForIdle()
    }

    @Test
    fun `break a PIN that comes and goes while renaming keeps the typed name`() {
        // Expected: the overlay covers Rename for a while, and the name being typed is still there after it.
        show()
        compose.runOnIdle { navigator.open(Destination.Settings()) }
        compose.runOnIdle { navigator.open(Destination.Rename) }
        compose.waitForIdle()
        compose.onNodeWithTag(RenameTags.FIELD).performTextReplacement("Attic")
        compose.waitForIdle()
        compose.onNodeWithText("Attic").assertExists()
        send(EventType.CLIENT_CONNECTED, s0 = "MacBook Pro")
        send(EventType.PIN_SHOWN, i0 = 427, s0 = "MacBook Pro")
        send(EventType.PIN_CLEARED)
        compose.onNodeWithText("Attic").assertExists()
    }
}
