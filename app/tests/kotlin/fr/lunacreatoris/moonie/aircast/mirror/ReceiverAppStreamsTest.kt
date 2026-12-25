package fr.lunacreatoris.moonie.aircast.mirror

import androidx.activity.ComponentActivity
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.pressKey
import androidx.test.platform.app.InstrumentationRegistry
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.fake.FakeEngine
import fr.lunacreatoris.moonie.aircast.core.fake.FakeScenario
import fr.lunacreatoris.moonie.aircast.core.ui.AppInfo
import fr.lunacreatoris.moonie.aircast.core.ui.PlatformDiagnostics
import fr.lunacreatoris.moonie.aircast.engine.ConfigFactory
import fr.lunacreatoris.moonie.aircast.testing.RegisterActivity
import fr.lunacreatoris.moonie.aircast.ui.nav.Navigator
import fr.lunacreatoris.moonie.aircast.ui.screens.controls.QuickMenuTags
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.AudioTags
import kotlinx.coroutines.flow.MutableStateFlow
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.RuleChain
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/**
 * AirPlay audio in the whole app, on the fake engine: each phase draws its own layer, and the in-stream controls
 * (quick menu) work over it.
 */
@RunWith(RobolectricTestRunner::class)
class ReceiverAppStreamsTest {
    private val compose = createAndroidComposeRule<ComponentActivity>()

    @get:Rule
    val rules: RuleChain = RuleChain.outerRule(RegisterActivity(ComponentActivity::class.java)).around(compose)

    private val clock = ManualClock()
    private val navigator = Navigator()
    private val deviceId = DeviceId("02:11:22:33:44:55")
    private val tvName = MutableStateFlow("Living room TV")

    @Before
    fun keyMode() = InstrumentationRegistry.getInstrumentation().setInTouchMode(false)

    private fun show(
        scenario: FakeScenario,
        stored: ReceiverSettings = ReceiverSettings(customName = "Den"),
    ): FakeEngine {
        val engine = FakeEngine(scenario, clock)
        val deps =
            ReceiverAppDeps(
                engine = engine,
                settings = InMemorySettingsRepository(stored),
                toConfig = { ConfigFactory.from(it, deviceId, 1920, 1080, tvName.value) },
                app = AppInfo("0.1.0", "arm64-v8a"),
                tvName = tvName,
                clock = clock,
                platform = { PlatformDiagnostics() },
            )
        compose.setContent { ReceiverApp(deps, navigator) }
        compose.waitForIdle()
        return engine
    }

    private fun text(value: String) = compose.onNodeWithText(value)

    private fun tag(value: String) = compose.onNodeWithTag(value)

    private fun press(key: Key) {
        compose.onRoot().performKeyInput { pressKey(key) }
        compose.waitForIdle()
    }

    private fun FakeEngine.run(block: FakeEngine.() -> Unit) {
        compose.runOnIdle { block() }
        compose.waitForIdle()
    }

    @Test
    fun `audio shows its progress, then paused, and OK opens the quick menu over it`() {
        val engine = show(FakeScenario.AudioProgress)
        tag(AudioTags.PROGRESS).assertExists()
        text("1:24").assertExists()
        tag(AudioTags.PAUSED).assertDoesNotExist()
        engine.run { simulateAudioPaused(true) }
        tag(AudioTags.PAUSED).assertExists()
        text("Paused").assertExists()
        engine.run { simulateAudioPaused(false) }
        tag(AudioTags.PAUSED).assertDoesNotExist()
        press(Key.DirectionCenter)
        tag(QuickMenuTags.BAR).assertExists()
        text("Night Drive").assertExists()
    }
}
