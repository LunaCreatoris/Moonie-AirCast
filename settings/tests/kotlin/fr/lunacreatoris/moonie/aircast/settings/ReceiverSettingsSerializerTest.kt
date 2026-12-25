package fr.lunacreatoris.moonie.aircast.settings

import androidx.datastore.core.CorruptionException
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.MaxFps
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.Resolution
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertNull
import kotlin.test.assertTrue

class ReceiverSettingsSerializerTest {
    private val custom = ReceiverSettings(
        customName = "Den \\ back\\nslash",
        access = AccessMode.ASK,
        pairing = PairingExpiry.Forever,
        takeover = true,
        resolution = Resolution.R1280x720,
        fps = MaxFps.Fps30,
        hevc = false,
        avOffsetMs = -120,
        screenBorderPermille = 35,
        coverArt = false,
        nerd = true,
        startOnBoot = false,
        showOnConnect = false,
        updateCheckAsked = true,
        updateCheck = true,
        updateLastCheckEpochMs = 1_767_225_600_000L,
    )

    private fun text(s: String) = s.toByteArray(Charsets.UTF_8)

    @Test
    fun `round trip keeps every field`() {
        assertEquals(custom, ReceiverSettingsSerializer.decode(ReceiverSettingsSerializer.encode(custom)))
        assertEquals(ReceiverSettings(), ReceiverSettingsSerializer.decode(ReceiverSettingsSerializer.encode(ReceiverSettings())))
    }

    @Test
    fun `round trip keeps every enum value`() {
        for (a in AccessMode.entries) for (p in PairingExpiry.entries) {
            val s = ReceiverSettings(access = a, pairing = p)
            assertEquals(s, ReceiverSettingsSerializer.decode(ReceiverSettingsSerializer.encode(s)))
        }
        for (r in Resolution.entries) for (f in MaxFps.entries) {
            val s = ReceiverSettings(resolution = r, fps = f)
            assertEquals(s, ReceiverSettingsSerializer.decode(ReceiverSettingsSerializer.encode(s)))
        }
    }

    @Test
    fun `names with unicode, equals signs and escapes survive`() {
        for (name in listOf("a=b", "\u20ac \uD83C\uDF19", "\\n literal", "end\\", "back\\r\\n")) {
            val s = ReceiverSettings(customName = name)
            assertEquals(s, ReceiverSettingsSerializer.decode(ReceiverSettingsSerializer.encode(s)), name)
        }
    }

    @Test
    fun `a stored name holding a line break stays on its line but reads back as following the TV`() {
        // The rename screen refuses control characters (ReceiverName.problem), so such a stored name is not used.
        val bytes = ReceiverSettingsSerializer.encode(ReceiverSettings(customName = "line\nbreak", nerd = true))
        assertTrue(String(bytes, Charsets.UTF_8).contains("customName=line\\nbreak\n"))
        val read = ReceiverSettingsSerializer.decode(bytes)
        assertNull(read.customName)
        assertEquals(true, read.nerd)
    }

    @Test
    fun `the encoding is one line per field, in a fixed order, LF only`() {
        val expected = """
            schemaVersion=1
            customName=
            access=PIN
            pairing=Days30
            takeover=false
            resolution=MatchScreen
            fps=Fps60
            hevc=true
            avOffsetMs=0
            screenBorderPermille=0
            coverArt=true
            nerd=false
            startOnBoot=true
            showOnConnect=true
            updateCheckAsked=false
            updateCheck=false
            updateLastCheckEpochMs=
        """.trimIndent() + "\n"
        assertEquals(expected, ReceiverSettingsSerializer.encode(ReceiverSettings()).toString(Charsets.UTF_8))
    }

    @Test
    fun `no custom name is stored as an empty line and reads back as following the TV`() {
        val text = ReceiverSettingsSerializer.encode(ReceiverSettings()).toString(Charsets.UTF_8)
        assertTrue("customName=\n" in text)
        assertNull(ReceiverSettingsSerializer.decode(text("customName=\n")).customName)
        assertNull(ReceiverSettingsSerializer.decode(text("nerd=true\n")).customName)
    }

    @Test
    fun `a custom name survives a round trip`() {
        val s = ReceiverSettings(customName = "Kitchen")
        assertEquals("Kitchen", ReceiverSettingsSerializer.decode(ReceiverSettingsSerializer.encode(s)).customName)
    }

    @Test
    fun `the name key of earlier builds is ignored, so the receiver follows the TV`() {
        // Unreleased builds stored a fixed name under "name"; no migration (user decision): the key is unknown now.
        assertNull(ReceiverSettingsSerializer.decode(text("name=Moonie AirCast\nnerd=true\n")).customName)
        assertNull(ReceiverSettingsSerializer.decode(text("name=Den\n")).customName)
    }

    @Test
    fun `an empty file gives the defaults`() {
        assertEquals(ReceiverSettings(), ReceiverSettingsSerializer.decode(ByteArray(0)))
        assertEquals(ReceiverSettings(), ReceiverSettingsSerializer.decode(text("\n\n")))
    }

    @Test
    fun `missing, unknown and invalid values fall back field by field`() {
        val s = ReceiverSettingsSerializer.decode(
            text("customName=Attic\naccess=SOMETIMES\nfps=Fps30\nhevc=maybe\navOffsetMs=9000\nfuture=1\npairing=\n"),
        )
        assertEquals(ReceiverSettings(customName = "Attic", fps = MaxFps.Fps30), s)
        assertEquals(ReceiverSettings(), ReceiverSettingsSerializer.decode(text("customName=   \navOffsetMs=x\n")))
        assertEquals(500, ReceiverSettingsSerializer.decode(text("avOffsetMs=500\n")).avOffsetMs)
        assertEquals(0, ReceiverSettingsSerializer.decode(text("avOffsetMs=501\n")).avOffsetMs)
    }

    @Test
    fun `a screen border out of range or off its step falls back to none`() {
        assertEquals(100, ReceiverSettingsSerializer.decode(text("screenBorderPermille=100\n")).screenBorderPermille)
        assertEquals(35, ReceiverSettingsSerializer.decode(text("screenBorderPermille=35\n")).screenBorderPermille)
        for (bad in listOf("105", "-5", "33", "x", "", "2.5")) {
            assertEquals(0, ReceiverSettingsSerializer.decode(text("screenBorderPermille=$bad\nnerd=true\n")).screenBorderPermille, bad)
        }
    }

    @Test
    fun `the update check fields round trip`() {
        for (asked in listOf(false, true)) for (on in listOf(false, true)) {
            for (last in listOf(null, 0L, 1_767_225_600_000L, Long.MAX_VALUE)) {
                val s = ReceiverSettings(updateCheckAsked = asked, updateCheck = on, updateLastCheckEpochMs = last)
                assertEquals(s, ReceiverSettingsSerializer.decode(ReceiverSettingsSerializer.encode(s)), "$asked $on $last")
            }
        }
        val text = ReceiverSettingsSerializer.encode(ReceiverSettings(updateCheckAsked = true, updateLastCheckEpochMs = 42L)).toString(Charsets.UTF_8)
        assertTrue(text.endsWith("updateCheckAsked=true\nupdateCheck=false\nupdateLastCheckEpochMs=42\n"), text)
    }

    @Test
    fun `missing or unreadable update check fields fall back to off, not asked, never checked`() {
        assertEquals(ReceiverSettings(nerd = true), ReceiverSettingsSerializer.decode(text("nerd=true\n")))
        val garbage = ReceiverSettingsSerializer.decode(text("updateCheckAsked=yes\nupdateCheck=1\nupdateLastCheckEpochMs=soon\nnerd=true\n"))
        assertEquals(ReceiverSettings(nerd = true), garbage)
        for (bad in listOf("", "-1", "-0", "+5", " 5", "5 ", "1.5", "1e3", "99999999999999999999", "9223372036854775808", "\u0665")) {
            assertNull(ReceiverSettingsSerializer.decode(text("updateLastCheckEpochMs=$bad\nnerd=true\n")).updateLastCheckEpochMs, bad)
        }
        assertEquals(0L, ReceiverSettingsSerializer.decode(text("updateLastCheckEpochMs=0\n")).updateLastCheckEpochMs)
        assertEquals(Long.MAX_VALUE, ReceiverSettingsSerializer.decode(text("updateLastCheckEpochMs=9223372036854775807\n")).updateLastCheckEpochMs)
    }

    @Test
    fun `old or missing schema versions read as the current one`() {
        assertEquals(ReceiverSettings(nerd = true), ReceiverSettingsSerializer.decode(text("nerd=true\n")))
        assertEquals(ReceiverSettings(nerd = true), ReceiverSettingsSerializer.decode(text("schemaVersion=0\nnerd=true\n")))
        assertEquals(1, ReceiverSettingsSerializer.decode(text("schemaVersion=7\n")).schemaVersion)
    }

    @Test
    fun `CRLF files from another OS still read`() {
        assertEquals(ReceiverSettings(customName = "Den", nerd = true), ReceiverSettingsSerializer.decode(text("customName=Den\r\nnerd=true\r\n")))
    }

    @Test
    fun `text that is not settings is corrupt`() {
        assertFailsWith<CorruptionException> { ReceiverSettingsSerializer.decode(text("hello\n")) }
        assertFailsWith<CorruptionException> { ReceiverSettingsSerializer.decode(text("=value\n")) }
        assertFailsWith<CorruptionException> { ReceiverSettingsSerializer.decode(byteArrayOf(0xff.toByte(), 0xfe.toByte(), 0)) }
    }
}
