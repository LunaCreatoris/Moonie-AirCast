package fr.lunacreatoris.moonie.aircast.ui.screens.settings

import androidx.compose.foundation.focusGroup
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusDirection
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.rememberTextMeasurer
import fr.lunacreatoris.moonie.aircast.core.ui.SettingId
import fr.lunacreatoris.moonie.aircast.core.ui.SettingRow
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsUiState
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.BackLink
import fr.lunacreatoris.moonie.aircast.ui.components.Brand
import fr.lunacreatoris.moonie.aircast.ui.components.CheckRow
import fr.lunacreatoris.moonie.aircast.ui.components.CycleRow
import fr.lunacreatoris.moonie.aircast.ui.components.EditOverlayHost
import fr.lunacreatoris.moonie.aircast.ui.components.FadingScrollColumn
import fr.lunacreatoris.moonie.aircast.ui.components.InfoRow
import fr.lunacreatoris.moonie.aircast.ui.components.LinkRow
import fr.lunacreatoris.moonie.aircast.ui.components.ScreenBorderFrame
import fr.lunacreatoris.moonie.aircast.ui.components.ScreenTitle
import fr.lunacreatoris.moonie.aircast.ui.components.StepperRow
import fr.lunacreatoris.moonie.aircast.ui.components.ToggleRow
import fr.lunacreatoris.moonie.aircast.ui.components.fitOneLine
import fr.lunacreatoris.moonie.aircast.ui.components.revealWhenFocused
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import fr.lunacreatoris.moonie.aircast.ui.theme.msp

/** The smallest the title shrinks to when a translation is too long: two thirds of the board's 84 px. */
private val TITLE_MIN_SIZE = 56.msp

/** The board's screen padding (44 px top and bottom, 64 px at the sides), also the edit hint's corner. */
private val SCREEN_PADDING_H = 64.mpx
private val SCREEN_PADDING_V = 44.mpx

/** Test tags of the settings screen: one per section nav entry and one per row. */
object SettingsTags {
    /** The big "Settings" title above the section nav. */
    const val TITLE: String = "settings-title"

    fun nav(section: SettingsSection): String = "settings-nav-${section.name}"

    fun row(id: SettingId): String = "settings-row-${id.name}"

    /** The scrolling list of the current section's rows, and its fades while more rows are above or below. */
    const val ROWS: String = "settings-rows"
    const val MORE_ABOVE: String = "settings-rows-more-above"
    const val MORE_BELOW: String = "settings-rows-more-below"

    /** The app's brand at the foot of the nav column. */
    const val BRAND: String = "settings-brand"
}

/** What the settings rows ask for; the caller turns each into a repository update and an engine apply. */
interface SettingsCallbacks {
    /** A section entry got the focus or was pressed. */
    fun onSection(section: SettingsSection)

    /** A link row was pressed: open its screen. */
    fun onOpen(id: SettingId)

    fun onToggle(id: SettingId)

    /** A cycle row moved, to the next option ([forward]) or the previous one. */
    fun onCycle(id: SettingId, forward: Boolean)

    /** A stepper row (A/V sync, screen border) moved one step up ([up]) or down. */
    fun onStep(id: SettingId, up: Boolean)

    /** The Back link was pressed. */
    fun onBack()
}

/**
 * Settings (Settings.dc.html and its four section variants): the section nav on the left, the current section's
 * rows on the right. Moving the focus onto a section entry opens it; Left from the rows goes back to the current
 * section's entry, never to a neighbour (which would switch sections).
 *
 * [initialFocus] is the row to focus first, the one that opened the sub-screen the user comes back from; null
 * focuses the current section's entry. [initialEditing] starts that row in edit mode (goldens).
 *
 * Cycle rows and the steppers have an edit step (components/Edit.kt): while one is edited, the rest of the
 * screen dims and Back leaves edit mode instead of going back. While the screen border is edited, its calibration
 * frame ([ScreenBorderFrame]) shows where the mirrored picture will end, over the whole screen.
 */
@Composable
fun SettingsScreen(
    state: SettingsUiState,
    callbacks: SettingsCallbacks,
    modifier: Modifier = Modifier,
    initialFocus: SettingId? = null,
    initialEditing: Boolean = false,
) {
    val navRequesters = remember { SettingsSection.entries.associateWith { FocusRequester() } }
    val rowRequesters = remember { SettingId.entries.associateWith { FocusRequester() } }
    val currentNav = navRequesters.getValue(state.section)
    // Whether the screen border row is in edit mode: its calibration frame then shows over everything.
    var calibrating by remember { mutableStateOf(false) }
    val border = state.rows.firstOrNull { it.id == SettingId.ScreenBorder } as? SettingRow.Stepper

    Box(modifier.fillMaxSize()) {
        EditOverlayHost(Modifier.fillMaxSize(), hintPadding = PaddingValues(end = SCREEN_PADDING_H, bottom = SCREEN_PADDING_V)) {
            Row(
                Modifier.fillMaxSize().padding(horizontal = SCREEN_PADDING_H, vertical = SCREEN_PADDING_V),
                horizontalArrangement = Arrangement.spacedBy(56.mpx),
            ) {
                Column(Modifier.width(270.mpx).fillMaxHeight(), verticalArrangement = Arrangement.spacedBy(24.mpx)) {
                    BackLink(callbacks::onBack)
                    SettingsTitle(Modifier.fillMaxWidth().testTag(SettingsTags.TITLE))
                    FocusSectionNav(
                        sections = state.sections,
                        selected = state.section,
                        label = { sectionLabel(it) },
                        onSelect = callbacks::onSection,
                        requesters = navRequesters,
                        tag = SettingsTags::nav,
                    )
                    // The brand sits at the column's foot (the board's margin-top: auto), with no gap of its own.
                    Box(Modifier.weight(1f).fillMaxWidth(), contentAlignment = Alignment.BottomStart) {
                        Brand(
                            name = stringResource(R.string.settings_app_name),
                            version = stringResource(R.string.settings_version, state.app.version, state.app.abi),
                            markSize = 48.mpx,
                            modifier = Modifier.testTag(SettingsTags.BRAND),
                        )
                    }
                }

                Column(
                    Modifier
                        .weight(1f)
                        .fillMaxHeight()
                        .focusProperties {
                            // Right from the nav always lands on the section's first row, wherever the nav entry
                            // sits beside the rows (titles and rows change height with the language and the charter).
                            onEnter = {
                                val first = state.rows.firstOrNull { it.focusable }
                                if (requestedFocusDirection == FocusDirection.Right && first != null) {
                                    cancelFocusChange()
                                    rowRequesters.getValue(first.id).requestFocus()
                                }
                            }
                            onExit = {
                                if (requestedFocusDirection == FocusDirection.Left) {
                                    cancelFocusChange()
                                    currentNav.requestFocus()
                                }
                            }
                        }
                        .focusGroup(),
                ) {
                    // The section's intro stands in for a heading (the nav already names the section); the rows
                    // scroll under it when a language makes them taller than the screen.
                    AircastText(
                        sectionIntro(state.section),
                        modifier = Modifier.padding(start = 24.mpx, end = 24.mpx, top = 18.mpx, bottom = 26.mpx),
                        style = AircastType.Body,
                        color = AircastColors.InkSoft,
                    )
                    // A new scroll position per section: a section opens at its top.
                    val scroll = key(state.section) { rememberScrollState() }
                    FadingScrollColumn(
                        scroll,
                        Modifier.fillMaxWidth().weight(1f).testTag(SettingsTags.ROWS),
                        moreAboveTag = SettingsTags.MORE_ABOVE,
                        moreBelowTag = SettingsTags.MORE_BELOW,
                        spacing = 0.mpx,
                    ) {
                        for (row in state.rows) {
                            SettingsRowView(
                                row,
                                callbacks,
                                Modifier
                                    .revealWhenFocused()
                                    .testTag(SettingsTags.row(row.id))
                                    .focusRequester(rowRequesters.getValue(row.id)),
                                initiallyEditing = initialEditing && row.id == initialFocus,
                                onEditingChange = { editing -> if (row.id == SettingId.ScreenBorder) calibrating = editing },
                            )
                        }
                    }
                }
            }
        }
        if (calibrating && border != null) ScreenBorderFrame(border.value)
    }

    LaunchedEffect(Unit) {
        val target = initialFocus?.takeIf { id -> state.rows.any { it.id == id && it.focusable } }
        (target?.let(rowRequesters::getValue) ?: currentNav).requestFocus()
    }
}

/**
 * The "Settings" title in Ms Madi: on one line while it fits at [TITLE_MIN_SIZE] or more (the nav column is
 * narrow, and a title on two lines would push the brand off the screen), else on several lines, still never
 * splitting a word above that floor.
 */
@Composable
private fun SettingsTitle(modifier: Modifier) {
    val text = stringResource(R.string.settings_title)
    BoxWithConstraints(modifier) {
        val measurer = rememberTextMeasurer()
        val width = constraints.maxWidth
        val style = remember(text, width, measurer) {
            val oneLine = fitOneLine(measurer, text, AircastType.Title, width, TITLE_MIN_SIZE)
            val fits = measurer.measure(text, oneLine, softWrap = false, maxLines = 1).size.width <= width
            if (fits) oneLine else AircastType.Title
        }
        ScreenTitle(text, style = style, minFontSize = TITLE_MIN_SIZE)
    }
}

/** Whether a row takes the focus (every row but the info rows). */
private val SettingRow.focusable: Boolean
    get() = this !is SettingRow.Info

@Composable
private fun SettingsRowView(
    row: SettingRow,
    callbacks: SettingsCallbacks,
    modifier: Modifier,
    initiallyEditing: Boolean,
    onEditingChange: (Boolean) -> Unit,
) {
    val label = rowLabel(row.id)
    val hint = rowHint(row)
    when (row) {
        is SettingRow.Link -> LinkRow(
            label = label,
            hint = hint,
            value = row.value?.let { valueText(it) },
            onClick = { callbacks.onOpen(row.id) },
            modifier = modifier,
            valueMono = valueMono(row.value),
            danger = row.danger,
        )
        is SettingRow.Toggle -> ToggleRow(label, hint, row.on, { callbacks.onToggle(row.id) }, modifier)
        is SettingRow.Cycle -> CycleRow(
            label = label,
            hint = hint,
            value = optionLabel(row.selected),
            onPrevious = { callbacks.onCycle(row.id, forward = false) },
            onNext = { callbacks.onCycle(row.id, forward = true) },
            modifier = modifier,
            initiallyEditing = initiallyEditing,
        )
        is SettingRow.Stepper -> StepperRow(
            label = label,
            hint = hint,
            value = stepperValue(row),
            onDecrease = { callbacks.onStep(row.id, up = false) },
            onIncrease = { callbacks.onStep(row.id, up = true) },
            modifier = modifier,
            canDecrease = row.value > row.range.first,
            canIncrease = row.value < row.range.last,
            initiallyEditing = initiallyEditing,
            onEditingChange = onEditingChange,
        )
        is SettingRow.Check -> CheckRow(label, hint, { callbacks.onOpen(row.id) }, modifier)
        is SettingRow.Info -> InfoRow(label, hint, valueText(row.value), modifier, valueMono = valueMono(row.value))
    }
}
