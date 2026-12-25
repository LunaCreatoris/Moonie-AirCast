package fr.lunacreatoris.moonie.aircast.ui.screens.settings

import androidx.compose.runtime.Composable
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.Resolution
import fr.lunacreatoris.moonie.aircast.core.ui.CycleOption
import fr.lunacreatoris.moonie.aircast.core.ui.DeviceStatus
import fr.lunacreatoris.moonie.aircast.core.ui.PairedDeviceItem
import fr.lunacreatoris.moonie.aircast.core.ui.RowValue
import fr.lunacreatoris.moonie.aircast.core.ui.SettingId
import fr.lunacreatoris.moonie.aircast.core.ui.SettingRow
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection
import fr.lunacreatoris.moonie.aircast.core.ui.UpdateResult
import fr.lunacreatoris.moonie.aircast.core.ui.UpdateStatus
import fr.lunacreatoris.moonie.aircast.ui.R
import java.text.NumberFormat

/*
 * The words of the settings screens: every language-neutral value of the core UI states turned into its string
 * resource. Kept apart from the layouts so a test can check each value's text on its own.
 */

@Composable
internal fun sectionLabel(section: SettingsSection): String = stringResource(
    when (section) {
        SettingsSection.Receiver -> R.string.settings_section_receiver
        SettingsSection.Devices -> R.string.settings_section_devices
        SettingsSection.Playback -> R.string.settings_section_playback
        SettingsSection.System -> R.string.settings_section_system
        SettingsSection.About -> R.string.settings_section_about
    },
)

@Composable
internal fun sectionIntro(section: SettingsSection): String = stringResource(
    when (section) {
        SettingsSection.Receiver -> R.string.settings_intro_receiver
        SettingsSection.Devices -> R.string.settings_intro_devices
        SettingsSection.Playback -> R.string.settings_intro_playback
        SettingsSection.System -> R.string.settings_intro_system
        SettingsSection.About -> R.string.settings_intro_about
    },
)

@Composable
internal fun rowLabel(id: SettingId): String = stringResource(
    when (id) {
        SettingId.Name -> R.string.settings_name_label
        SettingId.Access -> R.string.settings_access_label
        SettingId.StartOnBoot -> R.string.settings_boot_label
        SettingId.ShowOnConnect -> R.string.settings_show_label
        SettingId.Takeover -> R.string.settings_takeover_label
        SettingId.PairedDevices -> R.string.settings_paired_label
        SettingId.Pairing -> R.string.settings_pairing_label
        SettingId.Resolution -> R.string.settings_resolution_label
        SettingId.Fps -> R.string.settings_fps_label
        SettingId.Hevc -> R.string.settings_hevc_label
        SettingId.ScreenBorder -> R.string.settings_border_label
        SettingId.AvSync -> R.string.settings_sync_label
        SettingId.CoverArt -> R.string.settings_cover_label
        SettingId.Network -> R.string.settings_network_label
        SettingId.Nerd -> R.string.settings_nerd_label
        SettingId.Diagnostics -> R.string.settings_diagnostics_label
        SettingId.Reset -> R.string.settings_reset_label
        SettingId.Version -> R.string.settings_version_label
        SettingId.Source -> R.string.settings_source_label
        SettingId.Licence -> R.string.settings_licence_label
        SettingId.Credits -> R.string.settings_credits_label
        SettingId.UpdateCheck -> R.string.settings_update_label
        SettingId.CheckNow -> R.string.settings_check_label
        SettingId.NewVersion -> R.string.settings_new_version_label
    },
)

/**
 * A row's hint. Some depend on the row's value: the access mode, the takeover and update switches, the A/V
 * offset, and Check now, whose hint says how the check goes.
 */
@Composable
internal fun rowHint(row: SettingRow): String = when (row) {
    is SettingRow.Cycle -> when (val option = row.selected) {
        is CycleOption.Access -> stringResource(
            when (option.mode) {
                AccessMode.PIN -> R.string.settings_access_pin_hint
                AccessMode.ASK -> R.string.settings_access_ask_hint
                AccessMode.OPEN -> R.string.settings_access_open_hint
            },
        )
        else -> fixedHint(row.id)
    }
    is SettingRow.Toggle -> when (row.id) {
        SettingId.Takeover ->
            stringResource(if (row.on) R.string.settings_takeover_on_hint else R.string.settings_takeover_off_hint)
        SettingId.UpdateCheck ->
            stringResource(if (row.on) R.string.settings_update_on_hint else R.string.settings_update_off_hint)
        else -> fixedHint(row.id)
    }
    is SettingRow.Check -> checkHint(row.status)
    is SettingRow.Stepper -> if (row.id == SettingId.AvSync) syncHint(row.value) else fixedHint(row.id)
    else -> fixedHint(row.id)
}

@Composable
private fun fixedHint(id: SettingId): String = stringResource(
    when (id) {
        SettingId.Name -> R.string.settings_name_hint
        SettingId.Access -> R.string.settings_access_pin_hint
        SettingId.StartOnBoot -> R.string.settings_boot_hint
        SettingId.ShowOnConnect -> R.string.settings_show_hint
        SettingId.Takeover -> R.string.settings_takeover_off_hint
        SettingId.PairedDevices -> R.string.settings_paired_hint
        SettingId.Pairing -> R.string.settings_pairing_hint
        SettingId.Resolution -> R.string.settings_resolution_hint
        SettingId.Fps -> R.string.settings_fps_hint
        SettingId.Hevc -> R.string.settings_hevc_hint
        SettingId.ScreenBorder -> R.string.settings_border_hint
        SettingId.AvSync -> R.string.settings_sync_zero_hint
        SettingId.CoverArt -> R.string.settings_cover_hint
        SettingId.Network -> R.string.settings_network_hint
        SettingId.Nerd -> R.string.settings_nerd_hint
        SettingId.Diagnostics -> R.string.settings_diagnostics_hint
        SettingId.Reset -> R.string.settings_reset_hint
        SettingId.Version -> R.string.settings_version_hint
        SettingId.Source -> R.string.settings_source_hint
        SettingId.Licence -> R.string.settings_licence_hint
        SettingId.Credits -> R.string.settings_credits_hint
        SettingId.UpdateCheck -> R.string.settings_update_off_hint
        SettingId.CheckNow -> R.string.settings_check_hint
        SettingId.NewVersion -> R.string.settings_new_version_hint
    },
)

/**
 * Check now's hint: what the row does, "Checking..." while a check runs, then the result of the check the user
 * asked for, until the About section opens again.
 */
@Composable
internal fun checkHint(status: UpdateStatus): String {
    if (status.checking) return stringResource(R.string.settings_check_checking)
    return when (status.result) {
        UpdateResult.Newer -> status.available?.let { stringResource(R.string.settings_check_newer, it) }
            ?: stringResource(R.string.settings_check_hint)
        UpdateResult.Latest -> stringResource(R.string.settings_check_latest)
        UpdateResult.Failed -> stringResource(R.string.settings_check_failed)
        null -> stringResource(R.string.settings_check_hint)
    }
}

/** The A/V hint: which of sound and picture comes first, and by how much. */
@Composable
internal fun syncHint(offsetMs: Int): String = when {
    offsetMs > 0 -> stringResource(R.string.settings_sync_later_hint, offsetMs)
    offsetMs < 0 -> stringResource(R.string.settings_sync_earlier_hint, -offsetMs)
    else -> stringResource(R.string.settings_sync_zero_hint)
}

/** The A/V offset, signed: "+40 ms", a true minus sign (U+2212) for "-40 ms", "0 ms". */
@Composable
internal fun syncValue(offsetMs: Int): String = when {
    offsetMs > 0 -> stringResource(R.string.settings_sync_positive, offsetMs)
    offsetMs < 0 -> stringResource(R.string.settings_sync_negative, -offsetMs)
    else -> stringResource(R.string.settings_sync_zero)
}

/** A stepper row's value: the signed A/V offset, or the screen border as a percent. */
@Composable
internal fun stepperValue(row: SettingRow.Stepper): String = when (row.id) {
    SettingId.ScreenBorder -> borderValue(row.value)
    else -> syncValue(row.value)
}

/** The screen border, stored in per mille, as a percent with one decimal in the screen's language: "2.5%". */
@Composable
internal fun borderValue(permille: Int): String {
    val locale = LocalConfiguration.current.locales[0]
    val number = NumberFormat.getNumberInstance(locale).apply {
        minimumFractionDigits = 1
        maximumFractionDigits = 1
    }
    return stringResource(R.string.settings_border_value, number.format(permille / PER_MILLE_PER_PERCENT))
}

private const val PER_MILLE_PER_PERCENT = 10.0

@Composable
internal fun optionLabel(option: CycleOption): String = when (option) {
    is CycleOption.Access -> stringResource(
        when (option.mode) {
            AccessMode.PIN -> R.string.settings_access_pin
            AccessMode.ASK -> R.string.settings_access_ask
            AccessMode.OPEN -> R.string.settings_access_open
        },
    )
    is CycleOption.Pairing -> stringResource(
        when (option.expiry) {
            PairingExpiry.Days1 -> R.string.settings_pairing_1
            PairingExpiry.Days7 -> R.string.settings_pairing_7
            PairingExpiry.Days14 -> R.string.settings_pairing_14
            PairingExpiry.Days30 -> R.string.settings_pairing_30
            PairingExpiry.Days90 -> R.string.settings_pairing_90
            PairingExpiry.Forever -> R.string.settings_pairing_forever
        },
    )
    is CycleOption.Size -> when (val r = option.resolution) {
        Resolution.MatchScreen -> stringResource(R.string.settings_resolution_match)
        else -> stringResource(R.string.settings_resolution_size, r.width ?: 0, r.height ?: 0)
    }
    is CycleOption.FrameRate -> stringResource(R.string.settings_fps_value, option.fps.fps)
}

/** A row's value as text; [RowValue.Count] is a plain number. */
@Composable
internal fun valueText(value: RowValue): String = when (value) {
    is RowValue.Text -> value.text
    is RowValue.Count -> value.count.toString()
    is RowValue.Version -> stringResource(R.string.settings_version, value.app.version, value.app.abi)
    RowValue.NoNetwork -> stringResource(R.string.settings_network_none)
}

/** Whether a row's value is drawn in the monospaced font. */
internal fun valueMono(value: RowValue?): Boolean = when (value) {
    is RowValue.Text -> value.mono
    is RowValue.Version -> true
    RowValue.NoNetwork -> false
    is RowValue.Count, null -> false
}

/** The status line of a paired device: its last use and when it must pair again, or why it cannot connect. */
@Composable
internal fun deviceStatusText(item: PairedDeviceItem): String {
    val used = item.lastUsedDaysAgo?.let {
        if (it == 0) {
            stringResource(R.string.settings_device_used_today)
        } else {
            pluralStringResource(R.plurals.settings_device_used_days, it, it)
        }
    }
    val status = when (val s = item.status) {
        DeviceStatus.Blocked -> return stringResource(R.string.settings_device_blocked)
        DeviceStatus.Expired -> return stringResource(R.string.settings_device_expired)
        DeviceStatus.NeverExpires -> stringResource(R.string.settings_device_never_expires)
        is DeviceStatus.Expires -> pluralStringResource(R.plurals.settings_device_pin_again, s.daysLeft, s.daysLeft)
    }
    return if (used == null) status else stringResource(R.string.settings_device_join, used, status)
}

/** The Paired devices intro, which names the pairing time. */
@Composable
internal fun devicesIntro(pairingDays: Int?): String =
    if (pairingDays == null) {
        stringResource(R.string.settings_devices_intro_forever)
    } else {
        pluralStringResource(R.plurals.settings_devices_intro, pairingDays, pairingDays)
    }
