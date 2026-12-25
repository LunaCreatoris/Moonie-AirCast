package fr.lunacreatoris.moonie.aircast.ui.screens.settings

import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.ui.PairedDeviceItem
import fr.lunacreatoris.moonie.aircast.core.ui.PairedDevicesUiState
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.BackLink
import fr.lunacreatoris.moonie.aircast.ui.components.FadingScrollColumn
import fr.lunacreatoris.moonie.aircast.ui.components.LineIcon
import fr.lunacreatoris.moonie.aircast.ui.components.ScreenTitle
import fr.lunacreatoris.moonie.aircast.ui.components.rememberFocusState
import fr.lunacreatoris.moonie.aircast.ui.components.revealWhenFocused
import fr.lunacreatoris.moonie.aircast.ui.components.tvClickable
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.FocusInks
import fr.lunacreatoris.moonie.aircast.ui.theme.LocalInks
import fr.lunacreatoris.moonie.aircast.ui.theme.focusFill
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/** Test tags of the paired devices screen. */
object PairedDevicesTags {
    const val TITLE: String = "settings-devices-title"
    const val LIST: String = "settings-devices-list"

    /** The fades at the list's edges, shown while more devices are above or below the visible ones. */
    const val MORE_ABOVE: String = "settings-devices-more-above"
    const val MORE_BELOW: String = "settings-devices-more-below"

    fun remove(id: DeviceId): String = "settings-device-remove-${id.value}"

    fun block(id: DeviceId): String = "settings-device-block-${id.value}"
}

/** The phone outline of the mockup's device rows (PairedDevices.dc.html), as path data. */
private const val DEVICE_ICON =
    "M8.5 2h7a2.5 2.5 0 0 1 2.5 2.5v15a2.5 2.5 0 0 1-2.5 2.5h-7a2.5 2.5 0 0 1-2.5-2.5v-15a2.5 2.5 0 0 1 2.5-2.5z M11 18h2"

/**
 * Paired devices (PairedDevices.dc.html): each device with its last use and when it must pair again, Remove (not
 * for a blocked device) and Block or Unblock. The list scrolls with the focus when it is longer than the screen,
 * and fades out at an edge while more devices are past it.
 *
 * [focusIndex] is the device whose first button takes the focus on entry, as after a removal the next one does;
 * null focuses the first device, or the Back link when the list is empty.
 */
@Composable
fun PairedDevicesScreen(
    state: PairedDevicesUiState,
    onRemove: (DeviceId) -> Unit,
    onSetBlocked: (DeviceId, Boolean) -> Unit,
    onBack: () -> Unit,
    modifier: Modifier = Modifier,
    focusIndex: Int? = null,
) {
    val backFocus = remember { FocusRequester() }
    val rowFocus = remember(state.devices.size) { List(state.devices.size) { FocusRequester() } }
    Column(
        modifier.fillMaxSize().padding(horizontal = 64.mpx, vertical = 44.mpx),
        verticalArrangement = Arrangement.spacedBy(20.mpx),
    ) {
        BackLink(onBack, Modifier.focusRequester(backFocus), text = stringResource(R.string.settings_devices_back))
        Column(verticalArrangement = Arrangement.spacedBy(8.mpx)) {
            ScreenTitle(stringResource(R.string.settings_devices_title), Modifier.fillMaxWidth().testTag(PairedDevicesTags.TITLE))
            AircastText(devicesIntro(state.pairingDays), style = AircastType.Body, color = AircastColors.InkSoft)
        }
        val scroll = rememberScrollState()
        FadingScrollColumn(
            scroll,
            Modifier.fillMaxWidth().weight(1f).padding(top = 8.mpx).testTag(PairedDevicesTags.LIST),
            moreAboveTag = PairedDevicesTags.MORE_ABOVE,
            moreBelowTag = PairedDevicesTags.MORE_BELOW,
            spacing = 0.mpx,
        ) {
            if (state.empty) {
                EmptyList()
            } else {
                state.devices.forEachIndexed { index, item ->
                    DeviceRow(item, onRemove, onSetBlocked, rowFocus[index])
                }
            }
        }
    }
    LaunchedEffect(state.devices.size, focusIndex) {
        if (state.empty) {
            backFocus.requestFocus()
        } else {
            rowFocus[(focusIndex ?: 0).coerceIn(0, state.devices.lastIndex)].requestFocus()
        }
    }
}

@Composable
private fun DeviceRow(
    item: PairedDeviceItem,
    onRemove: (DeviceId) -> Unit,
    onSetBlocked: (DeviceId, Boolean) -> Unit,
    firstButton: FocusRequester,
) {
    Row(
        Modifier
            .fillMaxWidth()
            // A focused button scrolls its whole row into view, clear of the edge fades, not only itself.
            .revealWhenFocused()
            .heightIn(min = 84.mpx)
            .drawBehind {
                val line = 1.mpx.toPx()
                drawRect(AircastColors.Line, topLeft = Offset(0f, size.height - line), size = Size(size.width, line))
            }
            .alpha(if (item.blocked) 0.8f else 1f)
            .padding(horizontal = 24.mpx, vertical = 12.mpx),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(20.mpx),
    ) {
        LineIcon(DEVICE_ICON, AircastColors.InkSoft, 32.mpx, strokeWidth = 1.8f)
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.mpx)) {
            AircastText(
                // A device that paired with a name of nothing that shows still gets a readable row.
                item.name.ifEmpty { stringResource(R.string.settings_device_unnamed) },
                style = AircastType.Name,
                maxLines = 1,
            )
            AircastText(
                deviceStatusText(item),
                style = AircastType.Detail,
                color = if (item.blocked) AircastColors.Danger else AircastColors.Muted,
                maxLines = 1,
            )
        }
        if (item.canRemove) {
            ActionButton(
                stringResource(R.string.settings_device_remove),
                onClick = { onRemove(item.id) },
                modifier = Modifier.focusRequester(firstButton).testTag(PairedDevicesTags.remove(item.id)),
            )
        }
        ActionButton(
            stringResource(if (item.blocked) R.string.settings_device_unblock else R.string.settings_device_block),
            onClick = { onSetBlocked(item.id, !item.blocked) },
            modifier = (if (item.canRemove) Modifier else Modifier.focusRequester(firstButton))
                .testTag(PairedDevicesTags.block(item.id)),
            danger = !item.blocked,
        )
    }
}

/**
 * A device row's button: 48 px high, padded 20 px, square, a 1 px contour outline; focused, the chalk fill with
 * dark text. Local until promoted to the shared components.
 */
@Composable
private fun ActionButton(text: String, onClick: () -> Unit, modifier: Modifier = Modifier, danger: Boolean = false) {
    val focus = rememberFocusState()
    val focused = focus.focused.value
    Box(
        modifier
            .height(48.mpx)
            .tvClickable(focus, onClick = onClick)
            .semantics { role = Role.Button }
            .focusFill(focused)
            .border(1.mpx, if (focused) AircastColors.Ink else AircastColors.Contour)
            .padding(horizontal = 20.mpx),
        contentAlignment = Alignment.Center,
    ) {
        FocusInks(focused) {
            AircastText(
                text,
                style = AircastType.Detail,
                color = if (danger) LocalInks.current.danger else LocalInks.current.ink,
                maxLines = 1,
            )
        }
    }
}

@Composable
private fun EmptyList() {
    Box(
        Modifier
            .fillMaxWidth()
            .border(1.mpx, AircastColors.Line)
            .padding(horizontal = 24.mpx, vertical = 32.mpx),
        contentAlignment = Alignment.Center,
    ) {
        AircastText(
            stringResource(R.string.settings_devices_empty),
            style = AircastType.Body,
            color = AircastColors.Muted,
            textAlign = TextAlign.Center,
        )
    }
}
