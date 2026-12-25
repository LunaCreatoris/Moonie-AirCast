package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import androidx.activity.compose.BackHandler
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import fr.lunacreatoris.moonie.aircast.ui.R
import fr.lunacreatoris.moonie.aircast.ui.components.AircastButton
import fr.lunacreatoris.moonie.aircast.ui.components.ButtonKind
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/** Test tags of the update question. */
object UpdateQuestionTags {
    const val YES = "update-question-yes"
    const val NO = "update-question-no"
    const val BUTTONS = "update-question-buttons"
}

/**
 * The question asked once, over Home, before the app ever checks for a newer version: in the Ask overlay's
 * pattern, "Check automatically" takes the focus first (right, or down when a translation stacks the buttons,
 * then "Do not check"). Each answer calls [onAnswer]; Back calls [onLater], which stores nothing, so the question
 * comes back the next time the app opens. [yesFocused] false puts the first focus on "Do not check" (goldens).
 */
@Composable
fun UpdateQuestion(
    onAnswer: (enabled: Boolean) -> Unit,
    onLater: () -> Unit,
    modifier: Modifier = Modifier,
    yesFocused: Boolean = true,
) {
    BackHandler(onBack = onLater)
    val yesFocus = remember { FocusRequester() }
    val noFocus = remember { FocusRequester() }
    LaunchedEffect(Unit) { (if (yesFocused) yesFocus else noFocus).requestFocus() }
    StreamDialog(modifier) {
        Mark(56.mpx)
        AircastText(
            stringResource(R.string.update_question_title),
            style = AircastType.Heading,
            textAlign = TextAlign.Center,
        )
        AircastText(
            stringResource(R.string.update_question_body),
            style = AircastType.Body,
            color = AircastColors.InkSoft,
            textAlign = TextAlign.Center,
        )
        ButtonRow(Modifier.testTag(UpdateQuestionTags.BUTTONS)) {
            AircastButton(
                stringResource(R.string.update_question_yes),
                onClick = { onAnswer(true) },
                modifier = Modifier.focusRequester(yesFocus).testTag(UpdateQuestionTags.YES),
                kind = ButtonKind.Primary,
            )
            AircastButton(
                stringResource(R.string.update_question_no),
                onClick = { onAnswer(false) },
                modifier = Modifier.focusRequester(noFocus).testTag(UpdateQuestionTags.NO),
                kind = ButtonKind.Secondary,
            )
        }
    }
}
