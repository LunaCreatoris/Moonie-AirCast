package fr.lunacreatoris.moonie.aircast.ui.screens.settings

import androidx.compose.foundation.layout.Column
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.testTag
import fr.lunacreatoris.moonie.aircast.ui.components.SectionNavEntry

/**
 * The shared SectionNav (components/SectionNav.kt), drawn by the same entries, plus one [FocusRequester] per entry
 * from [requesters], so the screen can put the focus on the current section's entry (on entry, and when Left
 * leaves the rows). Local to the settings screens until the shared component takes the requesters.
 */
@Composable
internal fun <T> FocusSectionNav(
    sections: List<T>,
    selected: T,
    label: @Composable (T) -> String,
    onSelect: (T) -> Unit,
    requesters: Map<T, FocusRequester>,
    tag: (T) -> String,
    modifier: Modifier = Modifier,
) {
    Column(modifier) {
        for (section in sections) {
            SectionNavEntry(
                label(section),
                open = section == selected,
                onSelect = { onSelect(section) },
                modifier = Modifier.testTag(tag(section)).focusRequester(requesters.getValue(section)),
            )
        }
    }
}
