package fr.lunacreatoris.moonie.aircast.ui.screens.settings

import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.fake.FakeFixtures
import fr.lunacreatoris.moonie.aircast.core.ui.AppInfo
import fr.lunacreatoris.moonie.aircast.core.ui.SettingId
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection

/** Fixture data of the settings tests and goldens: the fake engine's values, never real ones. */
object SettingsFixtures {
    val app = AppInfo(FakeFixtures.APP_VERSION, FakeFixtures.ABI)

    /** The TV's own name, as Android TV reports it. */
    const val TV_NAME: String = "SHIELD"

    /** The settings every golden starts from: the defaults, under the fake receiver's name. */
    val defaults = ReceiverSettings(customName = FakeFixtures.RECEIVER_NAME)

    /** The fixed "now" of every test (ManualClock's start), in seconds. */
    val nowEpochS: Long = ManualClock().nowEpochS()

    /** Resolves settings the way the app will: the TV's name unless renamed, the display's 1920 x 1080 for Match screen. */
    fun toConfig(settings: ReceiverSettings) = ReceiverConfig(
        name = settings.nameOn(TV_NAME),
        deviceId = DeviceId("02:00:00:ac:00:01"),
        access = settings.access,
        pairing = settings.pairing,
        takeover = settings.takeover,
        maxWidth = settings.resolution.width ?: 1920,
        maxHeight = settings.resolution.height ?: 1080,
        maxFps = settings.fps.fps,
        hevc = settings.hevc,
        avOffsetMs = settings.avOffsetMs,
    )

    /** Callbacks that do nothing: goldens only draw. */
    object NoCallbacks : SettingsCallbacks {
        override fun onSection(section: SettingsSection) = Unit

        override fun onOpen(id: SettingId) = Unit

        override fun onToggle(id: SettingId) = Unit

        override fun onCycle(id: SettingId, forward: Boolean) = Unit

        override fun onStep(id: SettingId, up: Boolean) = Unit

        override fun onBack() = Unit
    }
}
