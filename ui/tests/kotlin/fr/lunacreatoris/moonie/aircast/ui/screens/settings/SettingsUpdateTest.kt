package fr.lunacreatoris.moonie.aircast.ui.screens.settings

import androidx.activity.ComponentActivity
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.pressKey
import androidx.compose.ui.test.requestFocus
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.fake.FakeEngine
import fr.lunacreatoris.moonie.aircast.core.fake.FakeScenario
import fr.lunacreatoris.moonie.aircast.core.ui.SettingId
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection
import fr.lunacreatoris.moonie.aircast.core.ui.UpdateStatus
import fr.lunacreatoris.moonie.aircast.core.update.ReleaseFields
import fr.lunacreatoris.moonie.aircast.core.update.UpdateController
import fr.lunacreatoris.moonie.aircast.core.update.UpdateTransport
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.nav.BackStack
import fr.lunacreatoris.moonie.aircast.ui.nav.Destination
import fr.lunacreatoris.moonie.aircast.ui.nav.Navigator
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import kotlin.coroutines.EmptyCoroutineContext

/** The About section's update rows, wired to an update check whose answers the test gives. */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class SettingsUpdateTest {
    @get:Rule
    val compose = createAndroidComposeRule<ComponentActivity>()

    @Before
    fun keyMode() = TvInput.useKeyMode()

    private val repository = InMemorySettingsRepository(SettingsFixtures.defaults)
    private val engine = FakeEngine(FakeScenario.Idle)
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private var answer = CompletableDeferred<UpdateTransport>()
    private var fetches = 0
    private lateinit var navigator: Navigator
    private lateinit var updates: UpdateController

    private val stored: ReceiverSettings get() = repository.settings.value

    @After
    fun stop() = scope.cancel()

    private fun show() {
        navigator = Navigator(BackStack(listOf(Destination.Home, Destination.Settings(SettingsSection.About))))
        updates = UpdateController(
            settings = repository,
            clock = ManualClock(),
            version = SettingsFixtures.app.version,
            scope = scope,
            fetch = {
                fetches++
                answer.await()
            },
            read = { ReleaseFields("v9.0.0") },
            parsing = EmptyCoroutineContext,
            log = {},
        )
        val controller = SettingsController(repository, engine, SettingsFixtures::toConfig)
        compose.setContent {
            TvInput.KeyMode {
                AircastTheme {
                    SettingsArea(navigator, controller, SettingsFixtures.app, SettingsFixtures.TV_NAME, ManualClock(), updates = updates)
                }
            }
        }
        compose.waitForIdle()
    }

    private fun focus(id: SettingId) {
        compose.onNodeWithTag(SettingsTags.row(id)).requestFocus()
        compose.waitForIdle()
    }

    private fun ok() {
        compose.onRoot().performKeyInput { pressKey(Key.DirectionCenter) }
        compose.waitForIdle()
    }

    private fun applied() = engine.calls.filterIsInstance<FakeEngine.Call.Apply>()

    @Test
    fun `About lists the switch, off, and Check now, with no New version row`() {
        show()
        compose.onNodeWithText("Check for updates automatically").assertExists()
        compose.onNodeWithText("The app does not contact GitHub on its own").assertExists()
        compose.onNodeWithText("Check now").assertExists()
        compose.onNodeWithTag(SettingsTags.row(SettingId.NewVersion)).assertDoesNotExist()
    }

    @Test
    fun `the switch goes to the update check, counts as the answer, and never reaches the engine`() {
        show()
        focus(SettingId.UpdateCheck)
        ok()
        assertTrue(stored.updateCheckAsked)
        assertTrue(stored.updateCheck)
        compose.onNodeWithText("Asks GitHub once a day, sending only the version number").assertExists()
        assertEquals(emptyList<FakeEngine.Call.Apply>(), applied())
    }

    @Test
    fun `Check now says it is checking, then shows a newer version in place and its row opens the release screen`() {
        show()
        focus(SettingId.CheckNow)
        ok()
        compose.onNodeWithText("Checking for a newer version…").assertExists()
        assertEquals(1, fetches)
        compose.runOnIdle { answer.complete(UpdateTransport.Response(200, ByteArray(0))) }
        compose.waitForIdle()
        compose.onNodeWithText("Version 9.0.0 is available").assertExists()
        compose.onNodeWithTag(SettingsTags.row(SettingId.NewVersion)).assertExists()
        compose.onNodeWithText("9.0.0").assertExists()
        assertEquals(Destination.Settings(SettingsSection.About), navigator.current)
        focus(SettingId.NewVersion)
        ok()
        assertEquals(Destination.Release, navigator.current)
        assertEquals(emptyList<FakeEngine.Call.Apply>(), applied())
    }

    @Test
    fun `a failed Check now says so, and opening About again clears the result`() {
        show()
        focus(SettingId.CheckNow)
        ok()
        compose.runOnIdle { answer.complete(UpdateTransport.Failure("timeout")) }
        compose.waitForIdle()
        compose.onNodeWithText("The check failed; try again later").assertExists()
        compose.runOnIdle { navigator.replace(Destination.Settings(SettingsSection.System)) }
        compose.waitForIdle()
        compose.runOnIdle { navigator.replace(Destination.Settings(SettingsSection.About)) }
        compose.waitForIdle()
        compose.onNodeWithText("The check failed; try again later").assertDoesNotExist()
        compose.onNodeWithText("Ask GitHub now whether a newer version is published").assertExists()
    }

    private fun reset() {
        compose.runOnIdle { navigator.open(Destination.ResetConfirm) }
        compose.waitForIdle()
        compose.onNodeWithText("Reset").performClick()
        compose.waitForIdle()
        assertEquals(Destination.Home, navigator.current)
    }

    @Test
    fun `Reset forgets the newer version found, and About shows no New version row`() {
        show()
        focus(SettingId.CheckNow)
        ok()
        compose.runOnIdle { answer.complete(UpdateTransport.Response(200, ByteArray(0))) }
        compose.waitForIdle()
        compose.onNodeWithTag(SettingsTags.row(SettingId.NewVersion)).assertExists()
        reset()
        assertEquals(UpdateStatus(), updates.status.value)
        compose.runOnIdle { navigator.open(Destination.Settings(SettingsSection.About)) }
        compose.waitForIdle()
        compose.onNodeWithTag(SettingsTags.row(SettingId.NewVersion)).assertDoesNotExist()
        compose.onNodeWithText("Version 9.0.0 is available").assertDoesNotExist()
    }

    @Test
    fun `a Check now still waiting when Reset is pressed shows nothing afterwards`() {
        show()
        focus(SettingId.CheckNow)
        ok()
        assertEquals(1, fetches)
        reset()
        compose.runOnIdle { answer.complete(UpdateTransport.Response(200, ByteArray(0))) }
        compose.waitForIdle()
        assertEquals(UpdateStatus(), updates.status.value)
        assertEquals(ReceiverSettings(), stored)
    }

    @Test
    fun `Check now with no newer version says this is the latest`() {
        show()
        focus(SettingId.CheckNow)
        ok()
        // GitHub answers 404 when the repository has no release yet: the running version is the latest.
        compose.runOnIdle { answer.complete(UpdateTransport.Response(404, ByteArray(0))) }
        compose.waitForIdle()
        compose.onNodeWithText("This is the latest version").assertExists()
    }
}
