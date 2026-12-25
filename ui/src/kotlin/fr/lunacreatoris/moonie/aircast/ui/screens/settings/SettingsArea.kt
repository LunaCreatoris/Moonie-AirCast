package fr.lunacreatoris.moonie.aircast.ui.screens.settings

import androidx.activity.compose.BackHandler
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import fr.lunacreatoris.moonie.aircast.core.Clock
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.PairedDevice
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.ui.AppInfo
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import fr.lunacreatoris.moonie.aircast.core.ui.SettingId
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection
import fr.lunacreatoris.moonie.aircast.core.ui.UpdateStatus
import fr.lunacreatoris.moonie.aircast.core.update.UpdateController
import fr.lunacreatoris.moonie.aircast.ui.nav.Destination
import fr.lunacreatoris.moonie.aircast.ui.nav.Navigator
import kotlinx.coroutines.launch

/** The destinations [SettingsArea] draws; the others (Home, the info screens) belong to other screens. */
fun isSettingsDestination(destination: Destination): Boolean = when (destination) {
    is Destination.Settings, Destination.Rename, Destination.PairedDevices, Destination.ResetConfirm -> true
    else -> false
}

/** The screen a settings link row opens, or null for a row that opens nothing. */
fun destinationOf(id: SettingId): Destination? = when (id) {
    SettingId.Name -> Destination.Rename
    SettingId.PairedDevices -> Destination.PairedDevices
    SettingId.Diagnostics -> Destination.Diagnostics
    SettingId.Reset -> Destination.ResetConfirm
    SettingId.Source -> Destination.Source
    SettingId.Licence -> Destination.Licence
    SettingId.Credits -> Destination.Credits
    SettingId.NewVersion -> Destination.Release
    else -> null
}

/**
 * The settings screens wired to the app: draws the current [navigator] destination when it is a settings one
 * ([isSettingsDestination]), and nothing otherwise. Every change goes through [controller] (stored, then applied
 * on the engine). Back goes one screen back: from a sub-screen to the section that opened it, from Settings to
 * Home. Reset erases everything and goes Home.
 *
 * [tvName] is the TV's own name: the receiver goes by it unless renamed, and Rename offers it back as a one-press
 * choice. [clock] dates the paired devices; [caret] is off in goldens.
 *
 * [updates] runs the optional update check: its switch and Check now go to it, never through [controller], since
 * the check's settings change nothing on the engine. Opening About clears the result of the last Check now, and
 * Reset also forgets the version found.
 * Without it (tests that do not exercise the check), the switch is stored through [controller] and Check now does
 * nothing.
 */
@Composable
fun SettingsArea(
    navigator: Navigator,
    controller: SettingsController,
    app: AppInfo,
    tvName: String,
    clock: Clock,
    modifier: Modifier = Modifier,
    caret: Boolean = true,
    updates: UpdateController? = null,
) {
    val destination = navigator.current
    val scope = rememberCoroutineScope()
    val settings by controller.settings.collectAsState(initial = null)
    val updateStatus = updates?.status?.collectAsState()?.value ?: UpdateStatus()
    LaunchedEffect(destination, updates) {
        if (destination == Destination.Settings(SettingsSection.About)) updates?.pageOpened()
    }
    val engineState by controller.receiver.state.collectAsState()
    var address by remember { mutableStateOf<String?>(null) }
    (engineState as? ReceiverState.Idle)?.address?.let { address = it }

    var devices by remember { mutableStateOf<List<PairedDevice>>(emptyList()) }
    var devicesVersion by remember { mutableIntStateOf(0) }
    var deviceFocus by remember { mutableStateOf<Int?>(null) }
    var returnFocus by remember { mutableStateOf<SettingId?>(null) }

    LaunchedEffect(destination, devicesVersion) {
        if (isSettingsDestination(destination)) devices = controller.pairedDevices()
    }

    BackHandler(enabled = isSettingsDestination(destination)) { navigator.back() }

    val current: ReceiverSettings = settings ?: return
    val onTv = app.copy(tvName = tvName)
    when (destination) {
        is Destination.Settings -> SettingsScreen(
            state = Reducers.settings(destination.section, current, onTv, devices.size, address, update = updateStatus),
            callbacks = object : SettingsCallbacks {
                override fun onSection(section: SettingsSection) {
                    returnFocus = null
                    navigator.replace(Destination.Settings(section))
                }

                override fun onOpen(id: SettingId) {
                    if (id == SettingId.CheckNow) {
                        updates?.checkNow()
                        return
                    }
                    val target = destinationOf(id) ?: return
                    returnFocus = id
                    deviceFocus = null
                    navigator.open(target)
                }

                override fun onToggle(id: SettingId) {
                    val check = updates
                    if (id == SettingId.UpdateCheck && check != null) {
                        check.setEnabled(!current.updateCheck)
                    } else {
                        scope.launch { controller.toggle(id) }
                    }
                }

                override fun onCycle(id: SettingId, forward: Boolean) {
                    scope.launch { controller.cycle(id, forward) }
                }

                override fun onStep(id: SettingId, up: Boolean) {
                    scope.launch { controller.step(id, up) }
                }

                override fun onBack() {
                    navigator.back()
                }
            },
            modifier = modifier,
            initialFocus = returnFocus,
        )
        Destination.Rename -> {
            var text by remember { mutableStateOf(current.nameOn(tvName)) }
            RenameScreen(
                state = Reducers.rename(text, tvName),
                onTextChange = { text = it },
                // Back to following the TV's name, renames of the TV included: stored at once, like Save.
                onUseTvName = {
                    scope.launch {
                        controller.useTvName()
                        navigator.back()
                    }
                },
                onSave = { scope.launch { if (controller.rename(text)) navigator.back() } },
                onCancel = { navigator.back() },
                modifier = modifier,
                caret = caret,
            )
        }
        Destination.PairedDevices -> {
            fun changed(id: DeviceId) {
                deviceFocus = devices.indexOfFirst { it.id == id }.takeIf { it >= 0 }
                devicesVersion++
            }
            PairedDevicesScreen(
                state = Reducers.pairedDevices(devices, current, clock.nowEpochS()),
                onRemove = { id ->
                    controller.removeDevice(id)
                    changed(id)
                },
                onSetBlocked = { id, blocked ->
                    controller.setBlocked(id, blocked)
                    changed(id)
                },
                onBack = { navigator.back() },
                modifier = modifier,
                focusIndex = deviceFocus,
            )
        }
        Destination.ResetConfirm -> ResetScreen(
            onCancel = { navigator.back() },
            onReset = {
                scope.launch {
                    // Before, so a check under way sends nothing more; after, for one started while resetting.
                    updates?.reset()
                    controller.reset()
                    updates?.reset()
                    returnFocus = null
                    navigator.open(Destination.Home)
                }
            },
            modifier = modifier,
        )
        else -> Unit
    }
}
