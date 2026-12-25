package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.FocusInks
import fr.lunacreatoris.moonie.aircast.ui.theme.LocalInks
import fr.lunacreatoris.moonie.aircast.ui.theme.focusFill
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/** Test tags of the section nav's parts. */
object SectionNavTags {
    /** The mark under the open section's label. */
    const val OPEN_MARK: String = "section-nav-open-mark"
}

/**
 * The settings section list: one 56 px text entry per section. The open one is written in ink with the app trait
 * under it (in the label's dark ink when focused, as the app colour does not show on chalk), the others soft; the
 * focused one is filled in chalk. Moving the focus onto an entry opens its section, as TV settings do, and OK does
 * too.
 */
@Composable
fun <T> SectionNav(
    sections: List<T>,
    selected: T,
    label: @Composable (T) -> String,
    onSelect: (T) -> Unit,
    modifier: Modifier = Modifier,
) {
    Column(modifier) {
        for (section in sections) {
            SectionNavEntry(label(section), section == selected, onSelect = { onSelect(section) })
        }
    }
}

/**
 * One entry of [SectionNav], also drawn by the settings screens' own nav (which adds focus requesters and tags
 * through [modifier]), so both always look the same.
 */
@Composable
internal fun SectionNavEntry(text: String, open: Boolean, onSelect: () -> Unit, modifier: Modifier = Modifier) {
    val focus = rememberFocusState()
    val focused = focus.focused.value
    Box(
        modifier
            .fillMaxWidth()
            .height(56.mpx)
            .onFocusChanged { if (it.isFocused && !open) onSelect() }
            .tvClickable(focus, onClick = onSelect)
            .semantics {
                role = Role.Tab
                this.selected = open
            }
            .focusFill(focused)
            .padding(horizontal = 18.mpx),
        contentAlignment = Alignment.CenterStart,
    ) {
        FocusInks(focused) {
            val inks = LocalInks.current
            // The trait's room is mirrored above the label, so the label stays centred in the entry.
            Column(Modifier.width(IntrinsicSize.Max).padding(top = 7.mpx), verticalArrangement = Arrangement.spacedBy(4.mpx)) {
                AircastText(text, style = AircastType.Name, color = if (open || focused) inks.ink else inks.soft, maxLines = 1)
                when {
                    // The app colour is a near-white that vanishes on chalk: focused, the trait takes the label's ink.
                    open && focused -> Box(
                        Modifier.fillMaxWidth().height(3.mpx).background(inks.ink).testTag(SectionNavTags.OPEN_MARK),
                    )
                    open -> AppTrait(Modifier.testTag(SectionNavTags.OPEN_MARK))
                    else -> Box(Modifier.height(3.mpx))
                }
            }
        }
    }
}

/** The "Back" link at the top of a sub-screen: a chevron and [text] (default "Back"), soft; focused, chalk. */
@Composable
fun BackLink(onClick: () -> Unit, modifier: Modifier = Modifier, text: String = stringResource(R.string.aircast_back)) {
    val focus = rememberFocusState()
    val focused = focus.focused.value
    Row(
        modifier
            .tvClickable(focus, onClick = onClick)
            .semantics { role = Role.Button }
            .focusFill(focused)
            .padding(horizontal = 10.mpx, vertical = 6.mpx),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.mpx),
    ) {
        FocusInks(focused) {
            val color = if (focused) LocalInks.current.ink else LocalInks.current.soft
            LineIcon(IconPaths.CHEVRON_LEFT, color, 20.mpx)
            AircastText(text, style = AircastType.Detail, color = color)
        }
    }
}
