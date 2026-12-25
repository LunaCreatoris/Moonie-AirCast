package fr.lunacreatoris.moonie.aircast.ui.screens.settings

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsFocusedAsState
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.text.BasicText
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.withStyle
import fr.lunacreatoris.moonie.aircast.core.ui.NameError
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import fr.lunacreatoris.moonie.aircast.core.ui.RenameUiState
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.AircastButton
import fr.lunacreatoris.moonie.aircast.ui.components.BackLink
import fr.lunacreatoris.moonie.aircast.ui.components.ButtonKind
import fr.lunacreatoris.moonie.aircast.ui.components.ScreenTitle
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/** Test tags of the rename screen. */
object RenameTags {
    const val TITLE: String = "settings-rename-title"
    const val FIELD: String = "settings-rename-field"
    const val SAVE: String = "settings-rename-save"
    const val USE_TV_NAME: String = "settings-rename-use-tv-name"
    const val CANCEL: String = "settings-rename-cancel"
}

/**
 * Name in AirPlay (Rename.dc.html): one text field typed with the system keyboard, then Save, "Use the TV's name"
 * or Cancel. A saved name stays fixed; "Use the TV's name" goes back to following the TV's own name, renames of
 * the TV included. An empty, too long or invalid name shows why in place of the rules line and cannot be saved.
 *
 * [caret] draws the text cursor; goldens turn it off, as a blinking caret is never byte-deterministic.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun RenameScreen(
    state: RenameUiState,
    onTextChange: (String) -> Unit,
    onUseTvName: () -> Unit,
    onSave: () -> Unit,
    onCancel: () -> Unit,
    modifier: Modifier = Modifier,
    caret: Boolean = true,
) {
    val fieldFocus = remember { FocusRequester() }
    val save = { if (state.error == null) onSave() }
    Column(
        modifier.fillMaxSize().padding(horizontal = 64.mpx, vertical = 44.mpx),
        verticalArrangement = Arrangement.spacedBy(32.mpx),
    ) {
        BackLink(onCancel, text = stringResource(R.string.settings_rename_back))

        Column(Modifier.widthIn(max = 820.mpx), verticalArrangement = Arrangement.spacedBy(12.mpx)) {
            ScreenTitle(stringResource(R.string.settings_rename_title), Modifier.testTag(RenameTags.TITLE))
            AircastText(stringResource(R.string.settings_rename_body), style = AircastType.Body, color = AircastColors.InkSoft)
        }

        Column(Modifier.widthIn(max = 820.mpx), verticalArrangement = Arrangement.spacedBy(10.mpx)) {
            val fieldLabel = stringResource(R.string.settings_rename_field)
            AircastText(fieldLabel, style = AircastType.Name, color = AircastColors.InkSoft)
            NameField(
                text = state.text,
                error = state.error != null,
                onTextChange = onTextChange,
                onDone = save,
                caret = caret,
                modifier = Modifier
                    .fillMaxWidth()
                    .focusRequester(fieldFocus)
                    .testTag(RenameTags.FIELD)
                    .semantics { contentDescription = fieldLabel },
            )
            RulesLine(state)
        }

        // The buttons wrap to a second line rather than run off the screen in a language with long labels.
        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(12.mpx),
            verticalArrangement = Arrangement.spacedBy(12.mpx),
        ) {
            AircastButton(
                stringResource(R.string.settings_rename_save),
                save,
                modifier = Modifier.testTag(RenameTags.SAVE),
                kind = ButtonKind.Primary,
            )
            AircastButton(
                stringResource(R.string.settings_rename_use_tv),
                onUseTvName,
                modifier = Modifier.testTag(RenameTags.USE_TV_NAME),
                kind = ButtonKind.Secondary,
            )
            AircastButton(
                stringResource(R.string.settings_rename_cancel),
                onCancel,
                modifier = Modifier.testTag(RenameTags.CANCEL),
                kind = ButtonKind.Secondary,
            )
        }
    }
    LaunchedEffect(Unit) { fieldFocus.requestFocus() }
}

/**
 * The 68 px field, square and flat: a 1 px contour; while the remote is on it, the raised tone behind it and an
 * ink outline (a chalk fill would hide the caret and the typed text); a 1 px danger outline on an error.
 */
@Composable
private fun NameField(
    text: String,
    error: Boolean,
    onTextChange: (String) -> Unit,
    onDone: () -> Unit,
    caret: Boolean,
    modifier: Modifier,
) {
    val interactions = remember { MutableInteractionSource() }
    val focused by interactions.collectIsFocusedAsState()
    val border = when {
        error -> AircastColors.Danger
        focused -> AircastColors.Ink
        else -> AircastColors.Contour
    }
    BasicTextField(
        value = text,
        onValueChange = onTextChange,
        modifier = modifier,
        singleLine = true,
        textStyle = AircastType.Lead.copy(color = AircastColors.Ink),
        cursorBrush = SolidColor(if (caret) AircastColors.Ink else Color.Transparent),
        keyboardOptions = KeyboardOptions(imeAction = ImeAction.Done),
        keyboardActions = KeyboardActions(onDone = { onDone() }),
        interactionSource = interactions,
        decorationBox = { inner ->
            Box(
                Modifier
                    .fillMaxWidth()
                    .height(68.mpx)
                    .background(if (focused) AircastColors.Raised else Color.Transparent)
                    .border(1.mpx, border)
                    .padding(horizontal = 20.mpx),
                contentAlignment = Alignment.CenterStart,
            ) { inner() }
        },
    )
}

/** "TV name: SHIELD, up to 40 characters...", the TV's name in bold; or the error, in the danger colour. */
@Composable
private fun RulesLine(state: RenameUiState) {
    val style = AircastType.Detail
    when (state.error) {
        NameError.Empty -> AircastText(stringResource(R.string.settings_rename_empty), style = style, color = AircastColors.Danger)
        NameError.Invalid -> AircastText(stringResource(R.string.settings_rename_invalid), style = style, color = AircastColors.Danger)
        NameError.TooLong -> AircastText(
            stringResource(R.string.settings_rename_too_long, Reducers.NAME_MAX_CHARS),
            style = style,
            color = AircastColors.Danger,
        )
        null -> {
            val marker = "\u0000"
            val template = stringResource(R.string.settings_rename_hint, marker, Reducers.NAME_MAX_CHARS)
            val before = template.substringBefore(marker)
            val after = template.substringAfter(marker)
            BasicText(
                buildAnnotatedString {
                    append(before)
                    withStyle(SpanStyle(color = AircastColors.InkSoft, fontWeight = FontWeight.W600)) { append(state.deviceName) }
                    append(after)
                },
                style = style.copy(color = AircastColors.Muted),
            )
        }
    }
}
