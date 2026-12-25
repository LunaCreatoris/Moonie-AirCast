package fr.lunacreatoris.moonie.aircast.ui.theme

import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.Font
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import fr.lunacreatoris.moonie.aircast.ui.R

/*
 * The Luna Creatoris charter, as Compose tokens.
 *
 * Size mapping: the approved mockups are 1280x720 px frames; the TV runs at 960x540 dp (the goldens' qualifier
 * w960dp-h540dp-land-television-xhdpi, 1920x1080 px). One mockup pixel is therefore 0.75 dp (and 0.75 sp for
 * text). Every size in the UI is written in mockup pixels through [mpx] and [msp], so a value can be checked
 * against the mockup by eye: 3.mpx is the mockup's 3 px line.
 *
 * The charter is black and chalk: text is chalk on the black ground, and the control the remote targets is filled
 * in chalk with its text turned black (see [AircastInks] and focusFill), so it shows from across the room.
 */

/** Mockup pixels per dp: 1280 px wide mockups on a 960 dp wide screen. */
const val MOCKUP_PX_PER_DP: Float = 1280f / 960f

/** A length given in mockup pixels. */
val Number.mpx: Dp get() = (toFloat() / MOCKUP_PX_PER_DP).dp

/** A text size given in mockup pixels. */
val Number.msp: TextUnit get() = (toFloat() / MOCKUP_PX_PER_DP).sp

/** The charter's colours. */
object AircastColors {
    /** The black ground of every screen. */
    val Ground = Color(0xFF0B0B0C)

    /** Floating things over the ground or a stream: the quick menu, the PIN cells. */
    val Raised = Color(0xFF1B1B1B)

    /** Chalk: the text colour, and the fill of the focused control. */
    val Ink = Color(0xFFECECEF)
    val InkSoft = Color(0xFFD5D5D8)
    val Muted = Color(0xFFA2A2A5)

    /** Separators (chalk at 18 %) and control outlines (chalk at 50 %). */
    val Line = Color(0x2EECECEF)
    val Contour = Color(0x80ECECEF)

    val Success = Color(0xFF6FD99B)
    val Warning = Color(0xFFD9A06F)
    val Danger = Color(0xFFD96F78)
    val Info = Color(0xFF6FB6D9)

    /** Progress only (the audio screen's bar). */
    val Lune = Color(0xFF6F7ED9)

    /** The app's own colour: the AppTrait underline only. */
    val App = Color(0xFFF3EAD8)

    /** The translucent ground behind floating panels over a stream, and the edit scrim. */
    val Veil = Color(0x990B0B0C)
}

/**
 * The text colours of one background: [ink] for text, [soft] and [muted] for less, the state colours for a state's
 * word, and the state dots ([successDot]...), which on chalk are more vivid than the word beside them.
 */
@Immutable
data class Inks(
    val ink: Color,
    val soft: Color,
    val muted: Color,
    val success: Color,
    val warning: Color,
    val danger: Color,
    val info: Color,
    val successDot: Color = success,
    val warningDot: Color = warning,
    val dangerDot: Color = danger,
    val infoDot: Color = info,
)

/** The text colours on the black ground and on a chalk fill (a focused control). */
object AircastInks {
    val OnGround = Inks(
        AircastColors.Ink,
        AircastColors.InkSoft,
        AircastColors.Muted,
        AircastColors.Success,
        AircastColors.Warning,
        AircastColors.Danger,
        AircastColors.Info,
    )

    /** Dark neutrals and darker state words, each readable on chalk, with vivid state dots. */
    val OnChalk = Inks(
        ink = Color(0xFF0B0B0C),
        soft = Color(0xFF29292C),
        muted = Color(0xFF5B5B5E),
        success = Color(0xFF006E36),
        warning = Color(0xFFA33F00),
        danger = Color(0xFFBE0F1B),
        info = Color(0xFF0063A0),
        successDot = Color(0xFF009648),
        warningDot = Color(0xFFE05A00),
        dangerDot = Color(0xFFE5202B),
        infoDot = Color(0xFF0088D6),
    )
}

/** The text colours of the background the content sits on; [AircastText] draws in its [Inks.ink] by default. */
val LocalInks = compositionLocalOf { AircastInks.OnGround }

/** Ms Madi, the charter's script face: screen titles and the receiver's name. */
val MsMadi: FontFamily = FontFamily(Font(R.font.ms_madi_regular, FontWeight.Normal))

/** Bricolage Grotesque at its three weights: text (460), names and headings (600), small headings (650). */
val Bricolage: FontFamily = FontFamily(
    Font(R.font.bricolage_text, FontWeight.W460),
    Font(R.font.bricolage_name, FontWeight.W600),
    Font(R.font.bricolage_subhead, FontWeight.W650),
)

/** Nunito Sans 460: button labels. */
val NunitoSans: FontFamily = FontFamily(Font(R.font.nunito_sans_label, FontWeight.W460))

/** IBM Plex Mono 500, embedded: versions, addresses, figures, the PIN. */
val PlexMono: FontFamily = FontFamily(Font(R.font.ibm_plex_mono_medium, FontWeight.W500))

/** The weights the embedded instances carry (Compose has no names for the in-between ones). */
private val FontWeight.Companion.W460: FontWeight get() = FontWeight(460)
private val FontWeight.Companion.W650: FontWeight get() = FontWeight(650)

/**
 * The text styles of the charter, by role; sizes in mockup pixels. Nothing is smaller than 18 px: the TV is read
 * from the sofa. Styles carry no colour: [AircastText] takes it from [LocalInks].
 */
object AircastType {
    private fun style(family: FontFamily, weight: FontWeight, size: Int, line: TextUnit = TextUnit.Unspecified) =
        TextStyle(fontFamily = family, fontWeight = weight, fontSize = size.msp, lineHeight = line)

    private fun bricolage(weight: Int, size: Int, line: Int? = null) =
        style(Bricolage, FontWeight(weight), size, line?.msp ?: TextUnit.Unspecified)

    private fun mono(size: Int) = style(PlexMono, FontWeight.W500, size)

    /** Home's receiver name (Ms Madi 132, 1.15 em). */
    val Hero = style(MsMadi, FontWeight.Normal, 132, 1.15.em)

    /** A screen's title (Ms Madi 84, 1.15 em). */
    val Title = style(MsMadi, FontWeight.Normal, 84, 1.15.em)

    /** An overlay's question or a dialog's title (44/53, 600). */
    val Heading = bricolage(600, 44, 53)

    /** The app's name beside its mark (28, 600). */
    val Brand = bricolage(600, 28)

    /** A row's label, a device's name (24/31, 600). */
    val Name = bricolage(600, 24, 31)

    /** A group heading inside a screen (24/31, 650). */
    val Subhead = bricolage(650, 24, 31)

    /** Home's hint under the name (26/39, 460). */
    val Lead = bricolage(460, 26, 39)

    /** Body text, a row's value (24/36, 460). */
    val Body = bricolage(460, 24, 36)

    /** A row's hint, notes, the back link (20/28, 460). */
    val Detail = bricolage(460, 20, 28)

    /** A button's label (Nunito Sans 18, 460, 0.35 em tracking; buttons write it in capitals). */
    val Button = style(NunitoSans, FontWeight.W460, 18).copy(letterSpacing = 0.35.em)

    /** The PIN's digits (Plex Mono 76). */
    val Code = mono(76)

    /** Monospaced values (22), small figures (20) and the nerd strip (18). */
    val Mono = mono(22)
    val MonoSmall = mono(20)
    val MonoDetail = mono(18)
}

/** The current default text style, as set by [AircastTheme] and changed by containers. */
val LocalTextStyle = staticCompositionLocalOf { AircastType.Body }

/** Wraps a screen in the charter: default text style and colours. Screens never pick fonts themselves. */
@Composable
fun AircastTheme(content: @Composable () -> Unit) {
    CompositionLocalProvider(
        LocalTextStyle provides AircastType.Body,
        LocalInks provides AircastInks.OnGround,
        content = content,
    )
}

/**
 * Text in the charter's fonts. [style] defaults to the current [LocalTextStyle]; [color] overrides its colour, and
 * with neither giving one the text is drawn in the current [LocalInks]' ink.
 */
@Composable
fun AircastText(
    text: String,
    modifier: Modifier = Modifier,
    style: TextStyle = LocalTextStyle.current,
    color: Color = Color.Unspecified,
    textAlign: TextAlign? = null,
    maxLines: Int = Int.MAX_VALUE,
) {
    val ink = LocalInks.current.ink
    val resolved = style.merge(
        TextStyle(
            color = if (color != Color.Unspecified) color else if (style.color != Color.Unspecified) style.color else ink,
            textAlign = textAlign ?: TextAlign.Unspecified,
        ),
    )
    BasicText(
        text = text,
        modifier = modifier,
        style = resolved,
        maxLines = maxLines,
        overflow = if (maxLines == Int.MAX_VALUE) TextOverflow.Clip else TextOverflow.Ellipsis,
    )
}
