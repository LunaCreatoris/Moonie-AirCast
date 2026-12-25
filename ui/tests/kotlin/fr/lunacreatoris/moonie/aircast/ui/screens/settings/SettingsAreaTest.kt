package fr.lunacreatoris.moonie.aircast.ui.screens.settings

import androidx.activity.ComponentActivity
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.assertIsNotDisplayed
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.performTextReplacement
import androidx.compose.ui.test.pressKey
import androidx.compose.ui.test.requestFocus
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.MaxFps
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.Resolution
import fr.lunacreatoris.moonie.aircast.core.fake.FakeEngine
import fr.lunacreatoris.moonie.aircast.core.fake.FakeScenario
import fr.lunacreatoris.moonie.aircast.core.ui.SettingId
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection
import fr.lunacreatoris.moonie.aircast.ui.components.EditTags
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.nav.BackStack
import fr.lunacreatoris.moonie.aircast.ui.nav.Destination
import fr.lunacreatoris.moonie.aircast.ui.nav.Navigator
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/** The settings screens wired to a settings repository and the fake engine, as the app runs them. */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class SettingsAreaTest {
    @get:Rule
    val compose = createAndroidComposeRule<ComponentActivity>()

    @Before
    fun keyMode() = TvInput.useKeyMode()

    private val repository = InMemorySettingsRepository(SettingsFixtures.defaults)
    private lateinit var engine: FakeEngine
    private lateinit var navigator: Navigator

    private val stored: ReceiverSettings get() = repository.settings.value

    private fun show(
        vararg stack: Destination = arrayOf(Destination.Settings()),
        scenario: FakeScenario = FakeScenario.Idle,
        tvName: String = SettingsFixtures.TV_NAME,
    ) {
        engine = FakeEngine(scenario)
        navigator = Navigator(BackStack(listOf(Destination.Home) + stack))
        val controller = SettingsController(repository, engine, SettingsFixtures::toConfig)
        compose.setContent {
            TvInput.KeyMode {
                AircastTheme {
                    SettingsArea(navigator, controller, SettingsFixtures.app, tvName, ManualClock())
                }
            }
        }
        compose.waitForIdle()
    }

    private fun press(key: Key) {
        compose.onRoot().performKeyInput { pressKey(key) }
        compose.waitForIdle()
    }

    private fun back() {
        compose.runOnUiThread { compose.activity.onBackPressedDispatcher.onBackPressed() }
        compose.waitForIdle()
    }

    private fun applied() = engine.calls.filterIsInstance<FakeEngine.Call.Apply>()

    @Test
    fun `a toggle from the remote is stored and applied`() {
        show()
        press(Key.DirectionRight) // Name in AirPlay
        press(Key.DirectionDown) // Access
        press(Key.DirectionDown) // Start on boot
        press(Key.DirectionCenter)
        assertEquals(false, stored.startOnBoot)
        assertEquals(1, applied().size)
        compose.onNodeWithTag(SettingsTags.row(SettingId.StartOnBoot)).assertIsFocused()
    }

    @Test
    fun `cycles and the stepper are stored and applied from edit mode`() {
        show(Destination.Settings(SettingsSection.Playback))
        compose.onNodeWithTag(SettingsTags.row(SettingId.Resolution)).requestFocus()
        press(Key.DirectionCenter)
        press(Key.DirectionRight)
        press(Key.DirectionCenter)
        press(Key.DirectionDown) // Frame rate
        press(Key.DirectionCenter)
        press(Key.DirectionLeft)
        press(Key.DirectionCenter)
        press(Key.DirectionDown) // HEVC
        press(Key.DirectionDown) // Screen border
        compose.onNodeWithTag(SettingsTags.row(SettingId.ScreenBorder)).assertIsFocused()
        press(Key.DirectionCenter)
        press(Key.DirectionRight)
        press(Key.DirectionCenter)
        press(Key.DirectionDown) // A/V sync
        compose.onNodeWithTag(SettingsTags.row(SettingId.AvSync)).assertIsFocused()
        press(Key.DirectionCenter)
        press(Key.DirectionRight)
        press(Key.DirectionRight)
        press(Key.DirectionLeft)
        press(Key.DirectionCenter)
        assertEquals(Resolution.R3840x2160, stored.resolution)
        assertEquals(MaxFps.Fps30, stored.fps)
        assertEquals(10, stored.avOffsetMs)
        assertEquals(5, stored.screenBorderPermille)
        assertEquals(30, engine.lastConfig!!.maxFps)
        assertEquals(10, engine.lastConfig!!.avOffsetMs)
        assertEquals(6, applied().size)
        compose.onNodeWithText("+10 ms").assertExists()
        compose.onNodeWithText("0.5%").assertExists()
    }

    @Test
    fun `Back in edit mode leaves edit mode and stays on Settings, the next Back goes back`() {
        show(Destination.Settings(SettingsSection.Playback))
        compose.onNodeWithTag(SettingsTags.row(SettingId.AvSync)).requestFocus()
        press(Key.DirectionCenter)
        compose.onNodeWithTag(EditTags.SCRIM).assertExists()
        // The remote's Back key.
        press(Key.Back)
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        assertEquals(Destination.Settings(SettingsSection.Playback), navigator.current)
        // The system's back, as a dispatcher callback rather than a key.
        press(Key.DirectionCenter)
        compose.onNodeWithTag(EditTags.SCRIM).assertExists()
        back()
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        assertEquals(Destination.Settings(SettingsSection.Playback), navigator.current)
        compose.onNodeWithTag(SettingsTags.row(SettingId.AvSync)).assertIsFocused()
        back()
        assertEquals(Destination.Home, navigator.current)
    }

    @Test
    fun `the paired count shows on Devices`() {
        show(Destination.Settings(SettingsSection.Devices))
        compose.onNodeWithText("3").assertExists()
    }

    @Test
    fun `the network address comes from the engine`() {
        show(Destination.Settings(SettingsSection.System))
        compose.onNodeWithText("192.0.2.42").assertExists()
    }

    @Test
    fun `back from a sub-screen returns to the section and row that opened it`() {
        show(Destination.Settings(SettingsSection.Devices))
        compose.onNodeWithTag(SettingsTags.row(SettingId.PairedDevices)).performClick()
        compose.waitForIdle()
        assertEquals(Destination.PairedDevices, navigator.current)
        back()
        assertEquals(Destination.Settings(SettingsSection.Devices), navigator.current)
        compose.onNodeWithTag(SettingsTags.row(SettingId.PairedDevices)).assertIsFocused()
        back()
        assertEquals(Destination.Home, navigator.current)
    }

    @Test
    fun `system links open their screens and come back to System`() {
        show(Destination.Settings(SettingsSection.System))
        compose.onNodeWithTag(SettingsTags.row(SettingId.Diagnostics)).performClick()
        compose.waitForIdle()
        assertEquals(Destination.Diagnostics, navigator.current)
        assertTrue(navigator.back())
        compose.waitForIdle()
        assertEquals(Destination.Settings(SettingsSection.System), navigator.current)
        compose.onNodeWithTag(SettingsTags.row(SettingId.Diagnostics)).assertIsFocused()
    }

    @Test
    fun `about links open the info screens`() {
        show(Destination.Settings(SettingsSection.About))
        for ((id, target) in listOf(
            SettingId.Source to Destination.Source,
            SettingId.Licence to Destination.Licence,
            SettingId.Credits to Destination.Credits,
        )) {
            compose.onNodeWithTag(SettingsTags.row(id)).performClick()
            compose.waitForIdle()
            assertEquals(target, navigator.current)
            navigator.back()
            compose.waitForIdle()
        }
        assertEquals(Destination.Settings(SettingsSection.About), navigator.current)
    }

    @Test
    fun `rename saves a valid name, stores and applies it, and returns to Receiver`() {
        show(Destination.Settings(), Destination.Rename)
        compose.onNodeWithTag(RenameTags.FIELD).assertIsFocused()
        compose.onNodeWithTag(RenameTags.FIELD).performTextReplacement("Den")
        compose.onNodeWithText("Save").performClick()
        compose.waitForIdle()
        assertEquals("Den", stored.customName)
        assertEquals("Den", engine.lastConfig!!.name)
        assertEquals(Destination.Settings(), navigator.current)
    }

    @Test
    fun `rename refuses an empty or too long name and says why`() {
        show(Destination.Settings(), Destination.Rename)
        compose.onNodeWithTag(RenameTags.FIELD).performTextReplacement("  ")
        compose.onNodeWithText("Type a name: the receiver needs one to show up in AirPlay").assertExists()
        compose.onNodeWithText("Save").performClick()
        compose.onNodeWithTag(RenameTags.FIELD).performTextReplacement("x".repeat(41))
        compose.onNodeWithText("Too long: AirPlay takes up to 40 characters").assertExists()
        compose.onNodeWithText("Save").performClick()
        compose.waitForIdle()
        assertEquals(SettingsFixtures.defaults.customName, stored.customName)
        assertEquals(emptyList<Any>(), applied())
        assertEquals(Destination.Rename, navigator.current)
    }

    @Test
    fun `rename refuses a name holding a control character and says why`() {
        show(Destination.Settings(), Destination.Rename)
        compose.onNodeWithTag(RenameTags.FIELD).performTextReplacement("Den\u0007")
        compose.onNodeWithText("Remove the hidden or control characters: AirPlay cannot show them").assertExists()
        compose.onNodeWithText("Save").performClick()
        compose.onNodeWithTag(RenameTags.FIELD).performTextReplacement("Den\u202ETV")
        compose.onNodeWithText("Remove the hidden or control characters: AirPlay cannot show them").assertExists()
        compose.onNodeWithText("Save").performClick()
        compose.waitForIdle()
        assertEquals(SettingsFixtures.defaults.customName, stored.customName)
        assertEquals(emptyList<Any>(), applied())
        assertEquals(Destination.Rename, navigator.current)
    }

    @Test
    fun `a dirty TV name shows in the field as the sanitised name the receiver announces`() {
        runBlocking { repository.update { it.copy(customName = null) } }
        show(Destination.Settings(), Destination.Rename, tvName = "Living\u0000room\u202E")
        compose.onNodeWithText("Living room", useUnmergedTree = true).assertExists()
        compose.onNodeWithText("Remove the hidden or control characters: AirPlay cannot show them").assertDoesNotExist()
    }

    @Test
    fun `use the TV's name drops the custom name, applies the TV's name and returns to Receiver`() {
        show(Destination.Settings(), Destination.Rename)
        compose.onNodeWithText("Use the TV's name").performClick()
        compose.waitForIdle()
        assertEquals(null, stored.customName)
        assertEquals("SHIELD", engine.lastConfig!!.name)
        assertEquals(Destination.Settings(), navigator.current)
        compose.onNodeWithTag(SettingsTags.row(SettingId.Name)).assertExists()
        compose.onNodeWithText("SHIELD").assertExists()
    }

    @Test
    fun `without a custom name the Name row and the field show the TV's name`() {
        runBlocking { repository.update { it.copy(customName = null) } }
        show(Destination.Settings())
        compose.onNodeWithText("SHIELD").assertExists()
        compose.onNodeWithTag(SettingsTags.row(SettingId.Name)).performClick()
        compose.waitForIdle()
        assertEquals(Destination.Rename, navigator.current)
        compose.onNodeWithText("SHIELD", useUnmergedTree = true).assertExists()
    }

    @Test
    fun `cancel stores nothing`() {
        show(Destination.Settings(), Destination.Rename)
        compose.onNodeWithTag(RenameTags.FIELD).performTextReplacement("Den")
        compose.onNodeWithText("Cancel").performClick()
        compose.waitForIdle()
        assertEquals(SettingsFixtures.defaults.customName, stored.customName)
        assertEquals(Destination.Settings(), navigator.current)
    }

    @Test
    fun `remove and block reach the engine, and the list follows`() {
        show(Destination.Settings(SettingsSection.Devices), Destination.PairedDevices)
        compose.onNodeWithTag(PairedDevicesTags.remove(DeviceId("phone-0001"))).assertIsFocused()
        compose.onNodeWithTag(PairedDevicesTags.block(DeviceId("mac-0001"))).performClick()
        compose.waitForIdle()
        compose.onNodeWithTag(PairedDevicesTags.remove(DeviceId("mac-0001"))).assertDoesNotExist()
        compose.onNodeWithTag(PairedDevicesTags.block(DeviceId("mac-0001"))).assertExists()
        compose.onNodeWithTag(PairedDevicesTags.remove(DeviceId("phone-0001"))).performClick()
        compose.waitForIdle()
        compose.onNodeWithText("iPhone").assertDoesNotExist()
        compose.onNodeWithTag(PairedDevicesTags.block(DeviceId("tablet-0001"))).performClick()
        compose.waitForIdle()
        assertEquals(
            listOf(
                FakeEngine.Call.SetBlocked(DeviceId("mac-0001"), true),
                FakeEngine.Call.RemoveDevice(DeviceId("phone-0001")),
                FakeEngine.Call.SetBlocked(DeviceId("tablet-0001"), false),
            ),
            engine.calls.filter { it is FakeEngine.Call.SetBlocked || it is FakeEngine.Call.RemoveDevice },
        )
        compose.onNodeWithText("Unblock").assertExists() // the MacBook, now blocked
    }

    @Test
    fun `after a removal the next device takes the focus`() {
        show(Destination.Settings(SettingsSection.Devices), Destination.PairedDevices)
        compose.onNodeWithTag(PairedDevicesTags.remove(DeviceId("phone-0001"))).performClick()
        compose.waitForIdle()
        compose.onNodeWithTag(PairedDevicesTags.remove(DeviceId("mac-0001"))).assertIsFocused()
    }

    @Test
    fun `an empty list says so and focuses Back`() {
        show(Destination.Settings(SettingsSection.Devices), Destination.PairedDevices, scenario = FakeScenario.EmptyDevices)
        compose.onNodeWithText("No paired device. A device that enters the PIN shows up here.").assertExists()
        compose.onNodeWithText("Settings").assertIsFocused()
    }

    @Test
    fun `a long list scrolls to its last device with the remote`() {
        show(Destination.Settings(SettingsSection.Devices), Destination.PairedDevices, scenario = FakeScenario.ManyDevices)
        compose.onNodeWithText(kotlinx.coroutines.runBlocking { engine.pairedDevices() }.last().name).assertIsNotDisplayed()
        repeat(20) { press(Key.DirectionDown) }
        val devices = kotlinx.coroutines.runBlocking { engine.pairedDevices() }
        compose.onNodeWithText(devices.first().name).assertIsNotDisplayed()
        compose.onNodeWithText(devices.last().name).assertIsDisplayed()
    }

    @Test
    fun `reset asks first, cancel keeps everything`() {
        show(Destination.Settings(SettingsSection.System), Destination.ResetConfirm)
        compose.onNodeWithText("Cancel").assertIsFocused()
        press(Key.DirectionCenter)
        assertEquals(Destination.Settings(SettingsSection.System), navigator.current)
        assertEquals(emptyList<Any>(), engine.calls)
    }

    @Test
    fun `reset erases settings and devices, applies the defaults and goes Home`() {
        show(Destination.Settings(SettingsSection.System), Destination.ResetConfirm)
        compose.onNodeWithText("Reset").performClick()
        compose.waitForIdle()
        assertEquals(ReceiverSettings(), stored)
        assertEquals(3, engine.calls.filterIsInstance<FakeEngine.Call.RemoveDevice>().size)
        assertEquals(SettingsFixtures.toConfig(ReceiverSettings()), engine.lastConfig)
        assertEquals(Destination.Home, navigator.current)
    }

    @Test
    fun `back on reset returns to System`() {
        show(Destination.Settings(SettingsSection.System), Destination.ResetConfirm)
        back()
        assertEquals(Destination.Settings(SettingsSection.System), navigator.current)
    }

    @Test
    fun `other destinations draw nothing and leave Back alone`() {
        show(Destination.Diagnostics)
        compose.onNodeWithText("Settings").assertDoesNotExist()
        assertFalse(isSettingsDestination(navigator.current))
    }
}
