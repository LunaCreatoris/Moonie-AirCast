package fr.lunacreatoris.moonie.aircast.ui.screens.settings

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.MaxFps
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.Resolution
import fr.lunacreatoris.moonie.aircast.core.fake.FakeEngine
import fr.lunacreatoris.moonie.aircast.core.fake.FakeFixtures
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import fr.lunacreatoris.moonie.aircast.core.ui.SettingId
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection
import fr.lunacreatoris.moonie.aircast.core.ui.UpdateResult
import fr.lunacreatoris.moonie.aircast.core.ui.UpdateStatus
import fr.lunacreatoris.moonie.aircast.ui.harness.GoldenHarness
import fr.lunacreatoris.moonie.aircast.ui.screens.settings.SettingsFixtures.NoCallbacks
import fr.lunacreatoris.moonie.aircast.ui.screens.settings.SettingsFixtures.app
import fr.lunacreatoris.moonie.aircast.ui.screens.settings.SettingsFixtures.defaults
import fr.lunacreatoris.moonie.aircast.ui.screens.settings.SettingsFixtures.nowEpochS
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/** Every settings screen and state, pinned to ui/tests/goldens/settings-*.png. */
@RunWith(RobolectricTestRunner::class)
class SettingsGoldensTest {
    private fun section(name: String, section: SettingsSection, settings: ReceiverSettings = defaults) =
        GoldenHarness.golden("settings-$name") {
            SettingsScreen(Reducers.settings(section, settings, app, pairedCount = 3, address = FakeFixtures.ADDRESS), NoCallbacks)
        }

    // Each section with its default values.

    @Test fun receiver() = section("receiver", SettingsSection.Receiver)

    @Test fun devices() = section("devices", SettingsSection.Devices)

    @Test fun videoAudio() = section("video-audio", SettingsSection.Playback)

    @Test fun system() = section("system", SettingsSection.System)

    @Test fun about() = section("about", SettingsSection.About)

    // Each cycle value once.

    @Test fun accessAsk() = section("access-ask", SettingsSection.Receiver, defaults.copy(access = AccessMode.ASK))

    @Test fun accessOpen() = section("access-open", SettingsSection.Receiver, defaults.copy(access = AccessMode.OPEN))

    @Test fun pairingForever() =
        section("pairing-forever", SettingsSection.Devices, defaults.copy(pairing = PairingExpiry.Forever))

    @Test fun resolution1080() =
        section("resolution-1080", SettingsSection.Playback, defaults.copy(resolution = Resolution.R1920x1080))

    @Test fun fps30() = section("fps-30", SettingsSection.Playback, defaults.copy(fps = MaxFps.Fps30))

    // Every toggle flipped from its default.

    @Test fun receiverToggles() = section(
        "receiver-toggles",
        SettingsSection.Receiver,
        defaults.copy(startOnBoot = false, showOnConnect = false, takeover = true),
    )

    @Test fun videoAudioToggles() =
        section("video-audio-toggles", SettingsSection.Playback, defaults.copy(hevc = false, coverArt = false))

    @Test fun systemNerd() = section("system-nerd", SettingsSection.System, defaults.copy(nerd = true))

    @Test fun systemNoNetwork() = GoldenHarness.golden("settings-system-no-network") {
        SettingsScreen(Reducers.settings(SettingsSection.System, defaults, app, 3, address = null), NoCallbacks)
    }

    // A/V sync, negative and positive.

    @Test fun syncNegative() = section("sync-negative", SettingsSection.Playback, defaults.copy(avOffsetMs = -40))

    @Test fun syncPositive() = section("sync-positive", SettingsSection.Playback, defaults.copy(avOffsetMs = 120))

    // The screen border, set.

    @Test fun borderSet() = section("border-set", SettingsSection.Playback, defaults.copy(screenBorderPermille = 35))

    // The edit step of the selectors: a row focused, then in edit mode (the rest dims, the hint shows).

    private fun focused(
        name: String,
        section: SettingsSection,
        id: SettingId,
        editing: Boolean,
        settings: ReceiverSettings = defaults,
    ) =
        GoldenHarness.golden("settings-$name") {
            SettingsScreen(
                Reducers.settings(section, settings, app, pairedCount = 3, address = FakeFixtures.ADDRESS),
                NoCallbacks,
                initialFocus = id,
                initialEditing = editing,
            )
        }

    @Test fun accessEditing() = focused("access-editing", SettingsSection.Receiver, SettingId.Access, editing = true)

    @Test fun syncFocused() = focused("sync-focused", SettingsSection.Playback, SettingId.AvSync, editing = false)

    @Test fun syncEditing() = focused("sync-editing", SettingsSection.Playback, SettingId.AvSync, editing = true)

    // The section's last row focused: the rows scroll so it shows whole, in every language.
    @Test fun videoAudioLastFocused() =
        focused("video-audio-last-focused", SettingsSection.Playback, SettingId.CoverArt, editing = false)

    // The screen border in edit mode draws its calibration frame: at the screen's edge at 0, inside the border else.

    @Test fun borderEditingZero() =
        focused("border-editing-zero", SettingsSection.Playback, SettingId.ScreenBorder, editing = true)

    @Test fun borderEditing() = focused(
        "border-editing",
        SettingsSection.Playback,
        SettingId.ScreenBorder,
        editing = true,
        settings = defaults.copy(screenBorderPermille = 35),
    )

    // The update check in About: switched on, then Check now checking and each of its results, the row focused so
    // it shows whole. A newer version adds its row under Version.

    private fun about(name: String, update: UpdateStatus, focus: SettingId, settings: ReceiverSettings = defaults) =
        GoldenHarness.golden("settings-about-update-$name") {
            SettingsScreen(
                Reducers.settings(SettingsSection.About, settings, app, pairedCount = 3, address = FakeFixtures.ADDRESS, update = update),
                NoCallbacks,
                initialFocus = focus,
            )
        }

    @Test fun aboutUpdateOn() = about(
        "on",
        UpdateStatus(),
        SettingId.UpdateCheck,
        defaults.copy(updateCheckAsked = true, updateCheck = true),
    )

    @Test fun aboutUpdateChecking() = about("checking", UpdateStatus(checking = true), SettingId.CheckNow)

    @Test fun aboutUpdateNewer() =
        about("newer", UpdateStatus(result = UpdateResult.Newer, available = NEWER_VERSION), SettingId.CheckNow)

    @Test fun aboutUpdateLatest() = about("latest", UpdateStatus(result = UpdateResult.Latest), SettingId.CheckNow)

    @Test fun aboutUpdateFailed() = about("failed", UpdateStatus(result = UpdateResult.Failed), SettingId.CheckNow)

    // Rename.

    private fun rename(name: String, text: String) = GoldenHarness.golden("settings-rename-$name") {
        RenameScreen(Reducers.rename(text, SettingsFixtures.TV_NAME), {}, {}, {}, {}, caret = false)
    }

    @Test fun renameDefault() = rename("default", FakeFixtures.RECEIVER_NAME)

    @Test fun renameEmpty() = rename("empty-error", "")

    @Test fun renameTooLong() = rename("too-long", "Living Room Shield on the second floor, left")

    // A bell character inside the name: the field draws nothing for it, the message says why it cannot be saved.
    @Test fun renameInvalid() = rename("invalid", "Living Room\u0007")

    // Paired devices.

    private fun devices(name: String, list: List<fr.lunacreatoris.moonie.aircast.core.PairedDevice>, focus: Int? = null) =
        GoldenHarness.golden("settings-devices-$name") {
            PairedDevicesScreen(Reducers.pairedDevices(list, defaults, nowEpochS), {}, { _, _ -> }, {}, focusIndex = focus)
        }

    @Test fun devicesList() = devices("list", FakeFixtures.pairedDevices(nowEpochS))

    @Test fun devicesBlocked() = devices(
        "blocked",
        FakeFixtures.pairedDevices(nowEpochS).map { if (it.name == "MacBook Pro") it.copy(blocked = true) else it },
        focus = 1,
    )

    @Test fun devicesEmpty() = devices("empty", emptyList())

    @Test fun devicesMany() = devices("many", FakeFixtures.manyPairedDevices(nowEpochS, FakeEngine.DEFAULT_SEED))

    // The same list scrolled to its last device: the fade moves to the top edge.
    @Test fun devicesManyEnd() =
        devices("many-end", FakeFixtures.manyPairedDevices(nowEpochS, FakeEngine.DEFAULT_SEED), focus = 13)

    @Test fun devicesForever() = GoldenHarness.golden("settings-devices-forever") {
        PairedDevicesScreen(
            Reducers.pairedDevices(FakeFixtures.pairedDevices(nowEpochS), defaults.copy(pairing = PairingExpiry.Forever), nowEpochS),
            {},
            { _, _ -> },
            {},
        )
    }

    // Reset.

    @Test fun reset() = GoldenHarness.golden("settings-reset") { ResetScreen({}, {}) }

    private companion object {
        /** The newer version the update check found, in every update golden. */
        const val NEWER_VERSION = "0.2.0"
    }
}
