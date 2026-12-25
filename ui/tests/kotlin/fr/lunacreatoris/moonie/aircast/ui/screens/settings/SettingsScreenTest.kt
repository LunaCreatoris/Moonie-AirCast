package fr.lunacreatoris.moonie.aircast.ui.screens.settings

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.pressKey
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.fake.FakeFixtures
import fr.lunacreatoris.moonie.aircast.core.ui.DeviceStatus
import fr.lunacreatoris.moonie.aircast.core.ui.PairedDeviceItem
import fr.lunacreatoris.moonie.aircast.core.ui.PairedDevicesUiState
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import fr.lunacreatoris.moonie.aircast.core.ui.SettingId
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection
import fr.lunacreatoris.moonie.aircast.ui.components.EditTags
import fr.lunacreatoris.moonie.aircast.ui.components.ScreenBorderTags
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import org.junit.Assert.assertEquals
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/** The settings screen on its own: focus, D-pad and the words of every value. */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class SettingsScreenTest {
    @get:Rule
    val compose = createComposeRule()

    @Before
    fun keyMode() = TvInput.useKeyMode()

    private class Recorder : SettingsCallbacks {
        val events = mutableListOf<String>()
        var section by mutableStateOf(SettingsSection.Receiver)

        override fun onSection(section: SettingsSection) {
            events += "section:$section"
            this.section = section
        }

        override fun onOpen(id: SettingId) {
            events += "open:$id"
        }

        override fun onToggle(id: SettingId) {
            events += "toggle:$id"
        }

        override fun onCycle(id: SettingId, forward: Boolean) {
            events += "cycle:$id:${if (forward) "next" else "prev"}"
        }

        override fun onStep(id: SettingId, up: Boolean) {
            events += "step:$id:${if (up) "up" else "down"}"
        }

        override fun onBack() {
            events += "back"
        }
    }

    private fun show(
        recorder: Recorder,
        settings: ReceiverSettings = SettingsFixtures.defaults,
        initialFocus: SettingId? = null,
    ) {
        compose.setContent {
            TvInput.KeyMode {
                AircastTheme {
                    SettingsScreen(
                        Reducers.settings(recorder.section, settings, SettingsFixtures.app, 3, FakeFixtures.ADDRESS),
                        recorder,
                        initialFocus = initialFocus,
                    )
                }
            }
        }
        compose.waitForIdle()
    }

    private fun press(key: Key) {
        compose.onRoot().performKeyInput { pressKey(key) }
        compose.waitForIdle()
    }

    @Test
    fun `the current section's entry takes the focus first`() {
        val recorder = Recorder().apply { section = SettingsSection.System }
        show(recorder)
        compose.onNodeWithTag(SettingsTags.nav(SettingsSection.System)).assertIsFocused()
        assertEquals(emptyList<String>(), recorder.events)
    }

    @Test
    fun `moving the focus down the nav opens each section`() {
        val recorder = Recorder()
        show(recorder)
        repeat(4) { press(Key.DirectionDown) }
        assertEquals(
            listOf("section:Devices", "section:Playback", "section:System", "section:About"),
            recorder.events,
        )
        compose.onNodeWithTag(SettingsTags.nav(SettingsSection.About)).assertIsFocused()
        compose.onNodeWithText("Moonie AirCast is free software.").assertExists()
    }

    @Test
    fun `right enters the rows and left comes back to the current section, not a neighbour`() {
        val recorder = Recorder()
        show(recorder)
        press(Key.DirectionRight)
        press(Key.DirectionDown)
        press(Key.DirectionDown)
        press(Key.DirectionDown)
        press(Key.DirectionDown)
        compose.onNodeWithTag(SettingsTags.row(SettingId.Takeover)).assertIsFocused()
        press(Key.DirectionLeft)
        compose.onNodeWithTag(SettingsTags.nav(SettingsSection.Receiver)).assertIsFocused()
        assertEquals(emptyList<String>(), recorder.events)
    }

    @Test
    fun `OK opens links and flips toggles, and enters edit mode on a cycle row`() {
        val recorder = Recorder()
        show(recorder, initialFocus = SettingId.Name)
        compose.onNodeWithTag(SettingsTags.row(SettingId.Name)).assertIsFocused()
        press(Key.DirectionCenter)
        press(Key.DirectionDown)
        press(Key.DirectionCenter)
        press(Key.DirectionRight)
        press(Key.DirectionLeft)
        press(Key.DirectionCenter)
        press(Key.DirectionDown)
        press(Key.DirectionCenter)
        assertEquals(
            listOf("open:Name", "cycle:Access:next", "cycle:Access:prev", "toggle:StartOnBoot"),
            recorder.events,
        )
    }

    private fun changeEvent(id: SettingId, forward: Boolean): String = when (id) {
        SettingId.AvSync, SettingId.ScreenBorder -> "step:$id:${if (forward) "up" else "down"}"
        else -> "cycle:$id:${if (forward) "next" else "prev"}"
    }

    /** Not in edit mode: right stays, left goes back to the section nav, nothing changes. */
    private fun leftReachesTheNav(section: SettingsSection, id: SettingId) {
        val recorder = Recorder().apply { this.section = section }
        show(recorder, initialFocus = id)
        compose.onNodeWithTag(SettingsTags.row(id)).assertIsFocused()
        press(Key.DirectionRight)
        compose.onNodeWithTag(SettingsTags.row(id)).assertIsFocused()
        press(Key.DirectionLeft)
        compose.onNodeWithTag(SettingsTags.nav(section)).assertIsFocused()
        assertEquals(emptyList<String>(), recorder.events)
    }

    /** OK enters edit mode (scrim and hint), left and right change the value, OK leaves it. */
    private fun okEditsAndLeftRightChange(
        section: SettingsSection,
        id: SettingId,
        settings: ReceiverSettings = SettingsFixtures.defaults,
    ) {
        val recorder = Recorder().apply { this.section = section }
        show(recorder, settings, initialFocus = id)
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        press(Key.DirectionCenter)
        compose.onNodeWithTag(EditTags.SCRIM).assertExists()
        compose.onNodeWithText("Press Back to quit").assertExists()
        press(Key.DirectionRight)
        press(Key.DirectionLeft)
        press(Key.DirectionLeft)
        compose.onNodeWithTag(SettingsTags.row(id)).assertIsFocused()
        press(Key.DirectionCenter)
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        press(Key.DirectionLeft)
        compose.onNodeWithTag(SettingsTags.nav(section)).assertIsFocused()
        assertEquals(
            listOf(changeEvent(id, true), changeEvent(id, false), changeEvent(id, false)),
            recorder.events,
        )
    }

    /** Back in edit mode leaves it, never goes back, and keeps the focus on the row. */
    private fun backLeavesEdit(section: SettingsSection, id: SettingId) {
        val recorder = Recorder().apply { this.section = section }
        show(recorder, initialFocus = id)
        press(Key.DirectionCenter)
        press(Key.Back)
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        compose.onNodeWithTag(SettingsTags.row(id)).assertIsFocused()
        press(Key.DirectionRight)
        assertEquals(emptyList<String>(), recorder.events)
    }

    @Test fun `access - left reaches the nav`() = leftReachesTheNav(SettingsSection.Receiver, SettingId.Access)

    @Test fun `access - OK edits`() = okEditsAndLeftRightChange(SettingsSection.Receiver, SettingId.Access)

    @Test fun `access - Back leaves edit`() = backLeavesEdit(SettingsSection.Receiver, SettingId.Access)

    @Test fun `pairing - left reaches the nav`() = leftReachesTheNav(SettingsSection.Devices, SettingId.Pairing)

    @Test fun `pairing - OK edits`() = okEditsAndLeftRightChange(SettingsSection.Devices, SettingId.Pairing)

    @Test fun `pairing - Back leaves edit`() = backLeavesEdit(SettingsSection.Devices, SettingId.Pairing)

    @Test fun `resolution - left reaches the nav`() = leftReachesTheNav(SettingsSection.Playback, SettingId.Resolution)

    @Test fun `resolution - OK edits`() = okEditsAndLeftRightChange(SettingsSection.Playback, SettingId.Resolution)

    @Test fun `resolution - Back leaves edit`() = backLeavesEdit(SettingsSection.Playback, SettingId.Resolution)

    @Test fun `frame rate - left reaches the nav`() = leftReachesTheNav(SettingsSection.Playback, SettingId.Fps)

    @Test fun `frame rate - OK edits`() = okEditsAndLeftRightChange(SettingsSection.Playback, SettingId.Fps)

    @Test fun `frame rate - Back leaves edit`() = backLeavesEdit(SettingsSection.Playback, SettingId.Fps)

    @Test fun `A-V sync - left reaches the nav`() = leftReachesTheNav(SettingsSection.Playback, SettingId.AvSync)

    @Test fun `A-V sync - OK edits`() = okEditsAndLeftRightChange(SettingsSection.Playback, SettingId.AvSync)

    @Test fun `A-V sync - Back leaves edit`() = backLeavesEdit(SettingsSection.Playback, SettingId.AvSync)

    @Test fun `screen border - left reaches the nav`() = leftReachesTheNav(SettingsSection.Playback, SettingId.ScreenBorder)

    // Set mid-range, so both marks step (at 0 the minus mark is at its end and left does nothing).
    @Test fun `screen border - OK edits`() = okEditsAndLeftRightChange(
        SettingsSection.Playback,
        SettingId.ScreenBorder,
        SettingsFixtures.defaults.copy(screenBorderPermille = 50),
    )

    @Test
    fun `screen border - left at 0 does not step below it`() {
        val recorder = Recorder().apply { section = SettingsSection.Playback }
        show(recorder, initialFocus = SettingId.ScreenBorder)
        press(Key.DirectionCenter)
        press(Key.DirectionLeft)
        press(Key.DirectionRight)
        assertEquals(listOf("step:ScreenBorder:up"), recorder.events)
    }

    @Test fun `screen border - Back leaves edit`() = backLeavesEdit(SettingsSection.Playback, SettingId.ScreenBorder)

    @Test
    fun `the calibration frame shows while the screen border is edited, and only then`() {
        val recorder = Recorder().apply { section = SettingsSection.Playback }
        show(recorder, initialFocus = SettingId.ScreenBorder)
        compose.onNodeWithTag(ScreenBorderTags.FRAME).assertDoesNotExist()
        press(Key.DirectionCenter)
        compose.onNodeWithTag(ScreenBorderTags.FRAME).assertExists()
        press(Key.DirectionCenter)
        compose.onNodeWithTag(ScreenBorderTags.FRAME).assertDoesNotExist()
        press(Key.DirectionCenter)
        press(Key.Back)
        compose.onNodeWithTag(ScreenBorderTags.FRAME).assertDoesNotExist()
        // Leaving the row ends its edit mode, and the frame goes with it.
        press(Key.DirectionCenter)
        compose.onNodeWithTag(ScreenBorderTags.FRAME).assertExists()
        press(Key.DirectionDown)
        compose.onNodeWithTag(ScreenBorderTags.FRAME).assertDoesNotExist()
    }

    @Test
    fun `editing another stepper or a cycle row shows no calibration frame`() {
        val recorder = Recorder().apply { section = SettingsSection.Playback }
        show(recorder, initialFocus = SettingId.AvSync)
        press(Key.DirectionCenter)
        compose.onNodeWithTag(EditTags.SCRIM).assertExists()
        compose.onNodeWithTag(ScreenBorderTags.FRAME).assertDoesNotExist()
        press(Key.Back)
        press(Key.DirectionUp)
        press(Key.DirectionUp)
        press(Key.DirectionUp)
        compose.onNodeWithTag(SettingsTags.row(SettingId.Fps)).assertIsFocused()
        press(Key.DirectionCenter)
        compose.onNodeWithTag(EditTags.SCRIM).assertExists()
        compose.onNodeWithTag(ScreenBorderTags.FRAME).assertDoesNotExist()
    }

    @Test
    fun `moving up or down out of a selector in edit mode ends it`() {
        val recorder = Recorder()
        show(recorder, initialFocus = SettingId.Access)
        press(Key.DirectionCenter)
        press(Key.DirectionDown)
        compose.onNodeWithTag(SettingsTags.row(SettingId.StartOnBoot)).assertIsFocused()
        compose.onNodeWithTag(EditTags.SCRIM).assertDoesNotExist()
        press(Key.DirectionUp)
        press(Key.DirectionRight)
        assertEquals(emptyList<String>(), recorder.events)
    }

    @Test
    fun `access hints follow the mode`() {
        show(Recorder(), SettingsFixtures.defaults.copy(access = AccessMode.OPEN))
        compose.onNodeWithText("Open").assertExists()
        compose.onNodeWithText("Anyone on this network can mirror").assertExists()
    }

    @Test
    fun `sync values are signed with a true minus`() {
        val recorder = Recorder().apply { section = SettingsSection.Playback }
        show(recorder, SettingsFixtures.defaults.copy(avOffsetMs = -40))
        compose.onNodeWithText("\u221240 ms").assertExists()
        compose.onNodeWithText("Picture shows 40 ms after the sound").assertExists()
    }

    @Test
    fun `the screen border reads as a percent with one decimal`() {
        val recorder = Recorder().apply { section = SettingsSection.Playback }
        show(recorder, SettingsFixtures.defaults.copy(screenBorderPermille = 25))
        compose.onNodeWithText("Screen border").assertExists()
        compose.onNodeWithText("2.5%").assertExists()
        compose.onNodeWithText("Shrinks the picture when the TV cuts off its edges").assertExists()
    }

    @Test
    fun `the screen border's top value is 10 percent`() {
        val recorder = Recorder().apply { section = SettingsSection.Playback }
        show(recorder, SettingsFixtures.defaults.copy(screenBorderPermille = 100))
        compose.onNodeWithText("10.0%").assertExists()
    }

    @Test
    fun `pairing and devices values read as on the mockup`() {
        val recorder = Recorder().apply { section = SettingsSection.Devices }
        show(recorder, SettingsFixtures.defaults.copy(pairing = PairingExpiry.Days1))
        compose.onNodeWithText("1 day").assertExists()
        compose.onNodeWithText("3").assertExists()
    }

    @Test
    fun `a paired device whose name cleans to nothing reads as an unnamed device`() {
        val state = PairedDevicesUiState(
            listOf(PairedDeviceItem(DeviceId("d"), "", DeviceStatus.NeverExpires)),
            pairingDays = null,
        )
        compose.setContent { TvInput.KeyMode { AircastTheme { PairedDevicesScreen(state, {}, { _, _ -> }, {}) } } }
        compose.waitForIdle()
        compose.onNodeWithText("Unnamed device").assertExists()
    }
}
