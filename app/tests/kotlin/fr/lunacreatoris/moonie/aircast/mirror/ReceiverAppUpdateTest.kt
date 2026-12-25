package fr.lunacreatoris.moonie.aircast.mirror

import androidx.activity.ComponentActivity
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.test.platform.app.InstrumentationRegistry
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ui.AppInfo
import fr.lunacreatoris.moonie.aircast.core.ui.PlatformDiagnostics
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection
import fr.lunacreatoris.moonie.aircast.core.ui.UpdateStatus
import fr.lunacreatoris.moonie.aircast.core.update.ReleaseFields
import fr.lunacreatoris.moonie.aircast.core.update.UpdateController
import fr.lunacreatoris.moonie.aircast.core.update.UpdateTransport
import fr.lunacreatoris.moonie.aircast.engine.ConfigFactory
import fr.lunacreatoris.moonie.aircast.engine.RealEngine
import fr.lunacreatoris.moonie.aircast.testing.FakeAdvertiser
import fr.lunacreatoris.moonie.aircast.testing.FakeEnvironment
import fr.lunacreatoris.moonie.aircast.testing.FakeNativeApi
import fr.lunacreatoris.moonie.aircast.testing.ManualEngineThread
import fr.lunacreatoris.moonie.aircast.testing.RegisterActivity
import fr.lunacreatoris.moonie.aircast.ui.nav.Destination
import fr.lunacreatoris.moonie.aircast.ui.nav.Navigator
import fr.lunacreatoris.moonie.aircast.ui.screens.info.ReleaseTags
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.HomeTags
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.UpdateQuestionTags
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.RuleChain
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import kotlin.coroutines.EmptyCoroutineContext
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

/**
 * The update check in the whole app: the question over Home until it is answered, giving way to every prompt,
 * and a newer version's sign on Home, its row in About and its screen.
 */
@RunWith(RobolectricTestRunner::class)
class ReceiverAppUpdateTest {
    private val compose = createAndroidComposeRule<ComponentActivity>()

    @get:Rule
    val rules: RuleChain = RuleChain.outerRule(RegisterActivity(ComponentActivity::class.java)).around(compose)

    private val native = FakeNativeApi()
    private val thread = ManualEngineThread()
    private val engine = RealEngine(native, "/data/files", FakeAdvertiser(), FakeEnvironment(), thread)
    private val settings = InMemorySettingsRepository(ReceiverSettings(customName = "Den"))
    private val navigator = Navigator()
    private val deviceId = DeviceId("02:11:22:33:44:55")
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private var fetches = 0
    private val updates =
        UpdateController(
            settings = settings,
            clock = ManualClock(),
            version = "0.1.0",
            scope = scope,
            fetch = {
                fetches++
                UpdateTransport.Response(200, ByteArray(0))
            },
            read = { ReleaseFields("v9.0.0") },
            parsing = EmptyCoroutineContext,
            log = {},
        )

    @Before
    fun keyMode() = InstrumentationRegistry.getInstrumentation().setInTouchMode(false)

    @After
    fun stop() = scope.cancel()

    private val stored: ReceiverSettings get() = settings.settings.value

    private fun show(withUpdates: Boolean = true) {
        runBlocking { engine.start(ConfigFactory.from(ReceiverSettings(customName = "Den"), deviceId, 1920, 1080, TV_NAME)) }
        val deps =
            ReceiverAppDeps(
                engine = engine,
                settings = settings,
                toConfig = { ConfigFactory.from(it, deviceId, 1920, 1080, TV_NAME) },
                app = AppInfo("0.1.0", "arm64-v8a"),
                tvName = MutableStateFlow(TV_NAME),
                clock = ManualClock(),
                platform = { PlatformDiagnostics() },
                updates = if (withUpdates) updates else null,
            )
        compose.setContent { ReceiverApp(deps, navigator) }
        compose.waitForIdle()
    }

    private fun send(
        type: EventType,
        session: Int = 3,
        i0: Int = 0,
        s0: String = "",
    ) {
        compose.runOnIdle { native.listener!!.onEvent(type.code, session, i0, 0, s0, "") }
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

    private fun question() = compose.onNodeWithText(QUESTION)

    @Test
    fun `the question shows over Home at first start, focused, and checks nothing before it is answered`() {
        show()
        question().assertExists()
        compose.onNodeWithTag(UpdateQuestionTags.YES).assertIsFocused()
        assertEquals(0, fetches)
    }

    @Test
    fun `Check automatically stores the answer, checks at once, and Home gets its focus back`() {
        show()
        compose.onNodeWithText("Check automatically").performClick()
        compose.waitForIdle()
        assertTrue(stored.updateCheckAsked)
        assertTrue(stored.updateCheck)
        question().assertDoesNotExist()
        assertEquals(1, fetches)
        compose.onNodeWithTag(HomeTags.SETTINGS).assertIsFocused()
    }

    @Test
    fun `Do not check stores the answer and never checks`() {
        show()
        compose.onNodeWithText("Do not check").performClick()
        compose.waitForIdle()
        assertTrue(stored.updateCheckAsked)
        assertFalse(stored.updateCheck)
        question().assertDoesNotExist()
        assertEquals(0, fetches)
    }

    @Test
    fun `Back puts the question off, storing nothing, and keeps the app on Home`() {
        show()
        back()
        question().assertDoesNotExist()
        assertFalse(stored.updateCheckAsked)
        assertEquals(Destination.Home, navigator.current)
        compose.onNodeWithTag(HomeTags.SETTINGS).assertIsFocused()
    }

    @Test
    fun `an answered question never shows again`() {
        runBlocking { settings.update { it.copy(updateCheckAsked = true) } }
        show()
        question().assertDoesNotExist()
    }

    @Test
    fun `without an update check there is no question`() {
        show(withUpdates = false)
        question().assertDoesNotExist()
    }

    @Test
    fun `a PIN wins over the question, which comes back once the PIN goes`() {
        show()
        send(EventType.CLIENT_CONNECTED, session = 5, s0 = "MacBook Pro")
        send(EventType.PIN_SHOWN, session = 5, i0 = 427, s0 = "MacBook Pro")
        compose.onNodeWithText("A device wants to connect").assertExists()
        question().assertDoesNotExist()
        send(EventType.PIN_CLEARED, session = 5)
        question().assertExists()
    }

    @Test
    fun `the question shows on Home only, never over a settings page`() {
        show()
        open(Destination.Settings())
        question().assertDoesNotExist()
        back()
        question().assertExists()
    }

    @Test
    fun `a Reset forgets the answer, so the question comes back`() {
        show()
        compose.onNodeWithText("Do not check").performClick()
        compose.waitForIdle()
        question().assertDoesNotExist()
        compose.runOnIdle { runBlocking { settings.reset() } }
        compose.waitForIdle()
        question().assertExists()
    }

    @Test
    fun `a newer version shows on Home, in About, and on its own screen with the fixed address`() {
        runBlocking { settings.update { it.copy(updateCheckAsked = true) } }
        show()
        compose.runOnIdle { updates.checkNow() }
        compose.waitForIdle()
        compose.onNodeWithText("Version 9.0.0 is available").assertExists()
        open(Destination.Settings(SettingsSection.About))
        compose.onNodeWithText("New version").performClick()
        compose.waitForIdle()
        assertEquals(Destination.Release, navigator.current)
        compose.onNodeWithTag(ReleaseTags.ADDRESS).assertExists()
        compose.onNodeWithText("github.com/LunaCreatoris/Moonie-AirCast/releases/latest").assertExists()
        back()
        assertEquals(Destination.Settings(SettingsSection.About), navigator.current)
    }

    @Test
    fun `a Reset takes the newer version's sign off Home`() {
        runBlocking { settings.update { it.copy(updateCheckAsked = true) } }
        show()
        compose.runOnIdle { updates.checkNow() }
        compose.waitForIdle()
        compose.onNodeWithText("Version 9.0.0 is available").assertExists()
        open(Destination.Settings(SettingsSection.System))
        open(Destination.ResetConfirm)
        compose.onNodeWithText("Reset").performClick()
        compose.waitForIdle()
        assertEquals(Destination.Home, navigator.current)
        compose.onNodeWithText("Version 9.0.0 is available").assertDoesNotExist()
        assertEquals(UpdateStatus(), updates.status.value)
    }

    @Test
    fun `the release screen with no newer version left goes back to About`() {
        runBlocking { settings.update { it.copy(updateCheckAsked = true) } }
        show()
        open(Destination.Settings(SettingsSection.About))
        open(Destination.Release)
        assertEquals(Destination.Settings(SettingsSection.About), navigator.current)
    }

    private companion object {
        const val TV_NAME = "Living room TV"
        const val QUESTION = "Check for updates automatically?"
    }
}
