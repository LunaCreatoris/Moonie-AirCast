package fr.lunacreatoris.moonie.aircast.ui.components

import androidx.compose.foundation.background
import androidx.compose.foundation.border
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
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.text
import androidx.compose.ui.text.AnnotatedString
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.FocusInks
import fr.lunacreatoris.moonie.aircast.ui.theme.LocalInks
import fr.lunacreatoris.moonie.aircast.ui.theme.focusFill
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import java.util.Locale

/** How a button looks at rest; focused, every kind is filled in chalk with dark text. */
enum class ButtonKind {
    /** The main choice (Allow, Save): an ink outline, the strongest at rest. */
    Primary,

    /** An ordinary choice (Cancel, Settings): a contour outline. */
    Secondary,

    /** A destructive choice (Reset, Deny): a danger outline and danger text. */
    Danger,
}

/** The outline of a button at rest. */
private fun outline(kind: ButtonKind): Color = when (kind) {
    ButtonKind.Primary -> AircastColors.Ink
    ButtonKind.Secondary -> AircastColors.Contour
    ButtonKind.Danger -> AircastColors.Danger
}

/**
 * A screen's button: 60 px high, square, padded 28 px, its label in capitals (in the app's language, so a German
 * ß becomes SS) in Nunito Sans with wide tracking. At rest a 1 px outline ([ButtonKind]) on the ground; focused,
 * the chalk fill with dark text. The label's semantics keep the text as written, so it is read and found as such.
 * An optional [leading] icon sits before the label, drawn in the label's colour.
 */
@Composable
fun AircastButton(
    text: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    kind: ButtonKind = ButtonKind.Secondary,
    leading: (@Composable (Color) -> Unit)? = null,
) {
    val focus = rememberFocusState()
    val focused = focus.focused.value
    Row(
        modifier
            .height(60.mpx)
            .tvClickable(focus, onClick = onClick)
            .semantics { role = Role.Button }
            .focusFill(focused)
            .border(1.mpx, if (focused) AircastColors.Ink else outline(kind))
            .padding(horizontal = 28.mpx),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.mpx),
    ) {
        FocusInks(focused) {
            val inks = LocalInks.current
            val color = if (kind == ButtonKind.Danger) inks.danger else inks.ink
            leading?.invoke(color)
            AircastText(
                capitals(text),
                modifier = Modifier.clearAndSetSemantics { this.text = AnnotatedString(text) },
                style = AircastType.Button,
                color = color,
                maxLines = 1,
            )
        }
    }
}

/** [text] in capitals by the rules of the app's current language. */
@Composable
private fun capitals(text: String): String {
    val locales = LocalConfiguration.current.locales
    return capitals(text, if (locales.isEmpty) Locale.ROOT else locales[0])
}

/** [text] in capitals by the rules of [locale] (a German ß becomes SS, a Turkish i takes its dot). */
internal fun capitals(text: String, locale: Locale): String = text.uppercase(locale)

/** Test tags of the menu buttons' parts. */
object MenuButtonTags {
    /** The mark under an active button's label. */
    const val ACTIVE_MARK: String = "menu-button-active-mark"
}

/**
 * A floating menu's button (the quick menu): 48 px high, square, padded 18 px, a 20 px label, no background until
 * focused, then the chalk fill. [active] (Nerd mode on, muted) writes the label in ink with the app trait under it,
 * which turns to the label's dark ink when focused, since the app colour does not show on chalk; an inactive one is
 * soft. An optional [leading] icon sits before the label, drawn in the label's colour.
 */
@Composable
fun MenuButton(
    text: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    active: Boolean = false,
    leading: (@Composable (Color) -> Unit)? = null,
) {
    val focus = rememberFocusState()
    val focused = focus.focused.value
    Row(
        modifier
            .height(48.mpx)
            .tvClickable(focus, onClick = onClick)
            .semantics { role = Role.Button }
            .focusFill(focused)
            .padding(horizontal = 18.mpx),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(10.mpx),
    ) {
        FocusInks(focused) {
            val inks = LocalInks.current
            val color = if (active || focused) inks.ink else inks.soft
            leading?.invoke(color)
            // The trait's room is mirrored above the label, so the label stays centred in the button.
            Column(Modifier.width(IntrinsicSize.Max).padding(top = 5.mpx), verticalArrangement = Arrangement.spacedBy(2.mpx)) {
                AircastText(text, style = AircastType.Detail, color = color, maxLines = 1)
                when {
                    // The app colour is a near-white that vanishes on chalk: focused, the mark takes the label's ink.
                    active && focused -> Box(
                        Modifier.fillMaxWidth().height(3.mpx).background(inks.ink).testTag(MenuButtonTags.ACTIVE_MARK),
                    )
                    active -> AppTrait(Modifier.testTag(MenuButtonTags.ACTIVE_MARK))
                    else -> Box(Modifier.height(3.mpx))
                }
            }
        }
    }
}
