package fr.lunacreatoris.moonie.aircast.ui.theme

import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class ThemeTest {
    @Test
    fun `mockup pixels map to three quarters of a dp`() {
        assertEquals(960.dp, 1280.mpx)
        assertEquals(540.dp, 720.mpx)
        assertEquals(3.dp, 4.mpx)
        assertEquals(15.sp, 20.msp)
        assertEquals(9.dp, FloatRadius)
    }

    @Test
    fun `charter colours`() {
        val expected = mapOf(
            AircastColors.Ground to 0xFF0B0B0C, AircastColors.Raised to 0xFF1B1B1B, AircastColors.Ink to 0xFFECECEF,
            AircastColors.InkSoft to 0xFFD5D5D8, AircastColors.Muted to 0xFFA2A2A5, AircastColors.Line to 0x2EECECEF,
            AircastColors.Contour to 0x80ECECEF, AircastColors.Success to 0xFF6FD99B, AircastColors.Warning to 0xFFD9A06F,
            AircastColors.Danger to 0xFFD96F78, AircastColors.Info to 0xFF6FB6D9, AircastColors.Lune to 0xFF6F7ED9,
            AircastColors.App to 0xFFF3EAD8, AircastColors.Veil to 0x990B0B0C,
        )
        for ((color, argb) in expected) assertEquals(argb.toInt(), color.toArgb())
    }

    @Test
    fun `inks on chalk are the dark forms, inks on the ground the charter's colours`() {
        with(AircastInks.OnGround) {
            assertEquals(
                listOf(AircastColors.Ink, AircastColors.InkSoft, AircastColors.Muted, AircastColors.Success, AircastColors.Warning, AircastColors.Danger, AircastColors.Info),
                listOf(ink, soft, muted, success, warning, danger, info),
            )
            // On the ground a state's dot and word share one light tint.
            assertEquals(listOf(success, warning, danger, info), listOf(successDot, warningDot, dangerDot, infoDot))
        }
        val chalk = listOf(
            0xFF0B0B0C, 0xFF29292C, 0xFF5B5B5E, 0xFF006E36, 0xFFA33F00, 0xFFBE0F1B, 0xFF0063A0,
            0xFF009648, 0xFFE05A00, 0xFFE5202B, 0xFF0088D6,
        )
        with(AircastInks.OnChalk) {
            val colors = listOf(ink, soft, muted, success, warning, danger, info, successDot, warningDot, dangerDot, infoDot)
            assertEquals(chalk.map { it.toInt() }, colors.map { it.toArgb() })
        }
    }

    @Test
    fun `the names from before the charter are gone`() {
        // Colour getters carry a mangled suffix (Color is a value class): getInk-xyz.
        fun List<String>.has(name: String) = any { it == "get$name" || it.startsWith("get$name-") }
        val colours = AircastColors::class.java.declaredMethods.map { it.name }
        assertTrue("the check finds the colours that remain", colours.has("Ink") && colours.has("Ground"))
        for (old in listOf("Surface", "Sunken", "LineStrong", "Faint", "Moon", "Backdrop", "Paper", "VeilStrong")) {
            assertTrue("AircastColors.$old is still there", !colours.has(old))
        }
        val roles = AircastType::class.java.declaredMethods.map { it.name }
        assertTrue("the check finds the roles that remain", roles.has("Body") && roles.has("Title"))
        val oldRoles = listOf(
            "Display", "CardTitle", "SectionTitle", "BodySmall", "RowLabel", "RowHint", "RowValue", "RowChoice", "Pill",
            "Nav", "Back", "Caption", "Overline", "MonoTiny",
        )
        for (old in oldRoles) assertTrue("AircastType.$old is still there", !roles.has(old))
    }

    @Test
    fun `type roles follow the charter's scale`() {
        data class Role(val family: Any, val weight: Int, val px: Int)
        val roles = mapOf(
            AircastType.Hero to Role(MsMadi, 400, 132), AircastType.Title to Role(MsMadi, 400, 84),
            AircastType.Heading to Role(Bricolage, 600, 44), AircastType.Brand to Role(Bricolage, 600, 28),
            AircastType.Name to Role(Bricolage, 600, 24), AircastType.Subhead to Role(Bricolage, 650, 24),
            AircastType.Lead to Role(Bricolage, 460, 26), AircastType.Body to Role(Bricolage, 460, 24),
            AircastType.Detail to Role(Bricolage, 460, 20), AircastType.Button to Role(NunitoSans, 460, 18),
            AircastType.Code to Role(PlexMono, 500, 76), AircastType.Mono to Role(PlexMono, 500, 22),
            AircastType.MonoSmall to Role(PlexMono, 500, 20), AircastType.MonoDetail to Role(PlexMono, 500, 18),
        )
        for ((style, role) in roles) {
            assertEquals(role.family, style.fontFamily)
            assertEquals(FontWeight(role.weight), style.fontWeight)
            assertEquals(role.px.msp, style.fontSize)
            assertTrue("nothing under 18 px", style.fontSize >= 18.msp)
        }
        assertEquals(1.15.em, AircastType.Hero.lineHeight)
        assertEquals(1.15.em, AircastType.Title.lineHeight)
        assertEquals(53.msp, AircastType.Heading.lineHeight)
        assertEquals(31.msp, AircastType.Name.lineHeight)
        assertEquals(39.msp, AircastType.Lead.lineHeight)
        assertEquals(36.msp, AircastType.Body.lineHeight)
        assertEquals(28.msp, AircastType.Detail.lineHeight)
        assertEquals(0.35.em, AircastType.Button.letterSpacing)
    }
}
