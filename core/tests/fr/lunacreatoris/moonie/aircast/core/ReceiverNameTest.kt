package fr.lunacreatoris.moonie.aircast.core

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** The shared name rules and the text helpers behind them. */
class ReceiverNameTest {
    @Test
    fun `controls, separators, lone surrogates and bidi overrides are unsafe, letters and marks are not`() {
        listOf(0x00, 0x07, 0x0A, 0x0D, 0x1B, 0x7F, 0x85, 0x2028, 0x2029, 0xD83D, 0x202A, 0x202E, 0x2066, 0x2069)
            .forEach { assertTrue(SafeText.isUnsafe(it), "U+%04X".format(it)) }
        listOf('A'.code, 0xE9, 0x05D0, 0x1F4FA, 0x200B, 0x200D, 0x200E, 0x200F, ' '.code)
            .forEach { assertFalse(SafeText.isUnsafe(it), "U+%04X".format(it)) }
    }

    @Test
    fun `spaces, zero-width characters, the BOM and fillers show nothing`() {
        assertFalse(SafeText.hasVisible("  \u200B\u200C\u200D\uFEFF\u00A0\u3164"))
        assertTrue(SafeText.hasVisible("\u200BTV"))
    }

    @Test
    fun `escape writes unsafe code points as code numbers and leaves the rest alone`() {
        assertEquals("Mac\\u{000A}error", SafeText.escape("Mac\nerror"))
        assertEquals("\\u{202E}gpj.exe", SafeText.escape("\u202Egpj.exe"))
        assertEquals("Caf\u00E9 \uD83D\uDCFA", SafeText.escape("Caf\u00E9 \uD83D\uDCFA"))
    }

    @Test
    fun `cutUtf8 never cuts inside a character`() {
        assertEquals("ab", SafeText.cutUtf8("abc", 2))
        assertEquals("\u00E9", SafeText.cutUtf8("\u00E9\u00E9", 3))
        assertEquals("", SafeText.cutUtf8("\uD83D\uDCFA", 3))
        assertEquals("\uD83D\uDCFA", SafeText.cutUtf8("\uD83D\uDCFAx", 4))
        assertEquals(6, SafeText.utf8Size("\u00E9\u05D0x\u0000"))
    }

    @Test
    fun `cutChars never splits a surrogate pair`() {
        assertEquals("a", SafeText.cutChars("a\uD83D\uDE00", 2))
        assertEquals("a\uD83D\uDE00", SafeText.cutChars("a\uD83D\uDE00b", 3))
        assertEquals("abc", SafeText.cutChars("abc", 10))
        assertEquals("", SafeText.cutChars("abc", 0))
    }

    @Test
    fun `problem keeps the 40-character and 63-byte rules and refuses unsafe and invisible names`() {
        assertNull(ReceiverName.problem("  Living room  "))
        assertNull(ReceiverName.problem("x".repeat(40)))
        assertEquals(ReceiverName.Problem.TooLong, ReceiverName.problem("x".repeat(41)))
        assertNull(ReceiverName.problem("\u00E9".repeat(31)))
        assertEquals(ReceiverName.Problem.TooLong, ReceiverName.problem("\u00E9".repeat(32)))
        assertEquals(ReceiverName.Problem.Empty, ReceiverName.problem(" \u200B "))
        assertEquals(ReceiverName.Problem.Unsafe, ReceiverName.problem("Den\u0000"))
        assertEquals(ReceiverName.Problem.Unsafe, ReceiverName.problem("Den\u202ETV"))
    }

    @Test
    fun `sanitize makes a TV name announceable and leaves a valid name as it is`() {
        assertEquals("Living room", ReceiverName.sanitize(" Living room "))
        assertEquals("Living room", ReceiverName.sanitize("Living\u0000room"))
        assertEquals("Living room", ReceiverName.sanitize("\u0000Living room\n"))
        assertEquals(ReceiverSettings.DEFAULT_NAME, ReceiverName.sanitize("\u0000\u200B"))
        assertEquals(ReceiverSettings.DEFAULT_NAME, ReceiverName.sanitize(""))
        assertEquals("x".repeat(63), ReceiverName.sanitize("x".repeat(100)))
        assertEquals("\u05D0".repeat(31), ReceiverName.sanitize("\u05D0".repeat(33)))
        // The cut never leaves a trailing space.
        assertEquals("x".repeat(61), ReceiverName.sanitize("x".repeat(61) + " \u00E9\u00E9"))
    }

    @Test
    fun `a client name loses its line breaks, controls and bidi overrides, collapsed to single spaces`() {
        assertEquals("", ClientName.display("\n".repeat(127)))
        assertEquals("Mac Book", ClientName.display("\n\nMac\r\n\t\u202E Book\u2028\n"))
        assertEquals("Allowed iPhone", ClientName.display("Allowed\u0000\u001B iPhone"))
        assertEquals("", ClientName.display("  \u200B\u2066  "))
        assertEquals("MacBook Pro", ClientName.display("MacBook Pro"))
        assertEquals("Caf\u00E9 \uD83D\uDCFA", ClientName.display("Caf\u00E9 \uD83D\uDCFA"))
    }

    @Test
    fun `a client name is cut to the size of an mDNS label, never inside a character`() {
        assertEquals("x".repeat(ClientName.MAX_BYTES), ClientName.display("x".repeat(200)))
        assertEquals("\u05D0".repeat(31), ClientName.display("\u05D0".repeat(64)))
        // The cut never leaves a trailing space.
        assertEquals("x".repeat(62), ClientName.display("x".repeat(62) + " " + "y".repeat(10)))
        assertTrue(SafeText.utf8Size(ClientName.display("\u00E9".repeat(100))) <= ClientName.MAX_BYTES)
    }

    // Audit (low): SafeText.hasVisible counts as drawn every code point that is not white space, a format
    // character, a Hangul filler or unsafe. Default-ignorable nonspacing marks (combining grapheme joiner,
    // variation selectors, Mongolian free variation selectors, Khmer inherent vowels) and the Braille blank draw
    // nothing, yet pass as visible, so ClientName.display keeps them and the screens skip their unnamed branch:
    // a hostile client named "\u034F" is asked about as "Allow ?" and listed as a blank paired device.
    @Test
    fun `a client name made only of marks or blanks that draw nothing cleans to empty`() {
        for (blank in listOf("\u034F", "\uFE0F", "\u180B", "\u17B4", "\uDB40\uDD00", "\u2800", "\u034F\uFE0F\u2800 \u034F")) {
            assertEquals("", ClientName.display(blank), "for ${blank.codePoints().toArray().joinToString { "U+%04X".format(it) }}")
        }
    }

    @Test
    fun `every default-ignorable code point and the Braille blank show nothing, what they decorate still shows`() {
        val ignorable = listOf(
            0x00AD, 0x034F, 0x061C, 0x115F, 0x1160, 0x17B4, 0x17B5, 0x180B, 0x180F, 0x200B, 0x200F, 0x202A, 0x202E,
            0x2060, 0x206F, 0x3164, 0xFE00, 0xFE0F, 0xFEFF, 0xFFA0, 0xFFF0, 0xFFF8, 0x1BCA0, 0x1BCA3, 0x1D173,
            0x1D17A, 0xE0000, 0xE0001, 0xE0100, 0xE01EF, 0xE0FFF,
        )
        for (cp in ignorable) {
            assertTrue(SafeText.isDefaultIgnorable(cp), "U+%04X".format(cp))
            assertTrue(SafeText.isInvisible(cp), "U+%04X".format(cp))
        }
        assertTrue(SafeText.isInvisible(0x2800))
        for (cp in listOf('A'.code, 0x0301, 0x17B6, 0x180A, 0x2801, 0x1D172, 0xE1000, 0xFE10)) {
            assertFalse(SafeText.isInvisible(cp), "U+%04X".format(cp))
        }
        // A variation selector after a symbol keeps the symbol, and the name, visible.
        assertEquals("\u2764\uFE0F TV", ClientName.display("\u2764\uFE0F TV"))
    }

    @Test
    fun `a receiver name of marks or blanks that draw nothing is empty and falls back to the default name`() {
        assertEquals(ReceiverName.Problem.Empty, ReceiverName.problem("\u034F\uFE0F\u2800"))
        assertEquals(ReceiverSettings.DEFAULT_NAME, ReceiverName.sanitize("\u2800\u2800 \uDB40\uDD00"))
        // A name that shows something keeps its blanks: only an empty-looking name is replaced.
        assertNull(ReceiverName.problem("Den\u2800"))
    }

    // Audit (low): U+1D159 MUSICAL SYMBOL NULL NOTEHEAD is a symbol (So) that draws nothing, like the Braille blank,
    // but it is neither white space, a format character nor default-ignorable, so it passes as visible: a client
    // named "\uD834\uDD59" is asked about as "Allow ?" and a receiver name of it is not replaced by the default.
    @Test
    fun `a name made only of musical null noteheads cleans to empty`() {
        assertTrue(SafeText.isInvisible(0x1D159), "U+1D159")
        assertEquals("", ClientName.display("\uD834\uDD59\uD834\uDD59"))
        assertEquals(ReceiverName.Problem.Empty, ReceiverName.problem("\uD834\uDD59"))
    }

    @Test
    fun `the Braille blank and the musical null notehead are the blank symbols, their neighbours draw`() {
        assertTrue(SafeText.isInvisible(0x2800))
        assertTrue(SafeText.isInvisible(0x1D159))
        // The other blank-drawing code points are caught by the general rules: fillers and the ideographic space
        // as invisible, the Khitan filler as a combining mark.
        for (cp in listOf(0x3164, 0xFFA0, 0x3000)) assertTrue(SafeText.isInvisible(cp), "U+%04X".format(cp))
        assertTrue(SafeText.isCombiningMark(0x16FE4))
        assertFalse(SafeText.isInvisible(0x2801))
        assertFalse(SafeText.isInvisible(0x1D158))
    }

    @Test
    fun `a name made only of combining marks shows nothing`() {
        for (marks in listOf("\u0301", "\u0301\u0302\u0303", "\u20DD", "\u0903", " \u0301 \u0308 ", "\uD81B\uDFE4")) {
            assertFalse(SafeText.hasVisible(marks), marks.codePoints().toArray().joinToString { "U+%04X".format(it) })
            assertEquals("", ClientName.display(marks))
            assertEquals(ReceiverName.Problem.Empty, ReceiverName.problem(marks))
            assertEquals(ReceiverSettings.DEFAULT_NAME, ReceiverName.sanitize(marks))
        }
        assertTrue(SafeText.hasVisible("e\u0301"))
    }

    @Test
    fun `stacked combining marks are capped after each base, and none is kept without a base`() {
        val zalgo = "Z" + "\u0301\u0302\u0303\u0304\u0305\u0306\u0307\u0308\u0309\u030A" + "a" + "\u0300".repeat(40) + "lgo"
        val capped = "Z\u0301\u0302\u0303\u0304\u0305\u0306\u0307\u0308a" + "\u0300".repeat(SafeText.MAX_MARKS_PER_BASE) + "lgo"
        assertEquals(8, SafeText.MAX_MARKS_PER_BASE)
        assertEquals(capped, SafeText.capMarks(zalgo))
        assertEquals(capped, ClientName.display(zalgo))
        assertEquals(capped, ReceiverName.sanitize(zalgo))
        assertEquals(ReceiverName.Problem.Unsafe, ReceiverName.problem(zalgo))
        // A joiner between marks does not start a new base.
        val seven = "\u0301".repeat(7)
        assertEquals("x$seven\u034F\u0303", SafeText.capMarks("x$seven\u034F\u0303\u0304"))
        // Marks at the start or after a space have no base and are dropped.
        assertEquals("Mac Pro", ClientName.display("\u0301Mac \u0302\u0303Pro"))
    }

    @Test
    fun `real text with its marks is left as it is`() {
        for (name in listOf("Phòng khách", "Vie\u0323\u0302t", "\u0E2B\u0E49\u0E2D\u0E07\u0E19\u0E31\u0E48\u0E07\u0E40\u0E25\u0E48\u0E19", "\u0915\u094D\u0937\u093F", "Caf\u00E9")) {
            assertEquals(name, SafeText.capMarks(name))
            assertNull(ReceiverName.problem(name), name)
            assertEquals(name, ClientName.display(name))
        }
    }

    // Audit (medium, usability): capMarks counts spacing marks (Mc) and caps every script at three marks per base,
    // but ordinary Myanmar words carry four: "\u1019\u103C\u102D\u102F\u1037" (myo, "city", as in Yangon) is
    // MA + medial RA (Mc) + I + U + dot below. Rename rejects such a name as Unsafe though nothing overflows, and
    // a client's name loses its last mark. Biblical Hebrew (shin + qamats + dagesh + shin dot + accent) is hit too.
    @Test
    fun `real Myanmar and pointed Hebrew words with four marks on one base are left as they are`() {
        val yangonCity = "\u101B\u1014\u103A\u1000\u102F\u1014\u103A\u1019\u103C\u102D\u102F\u1037"
        val fragrant = "\u1019\u103D\u103E\u1031\u1038"
        val shin = "\u05E9\u05B8\u05BC\u05C1\u0591\u05DC"
        for (name in listOf(yangonCity, fragrant, shin)) {
            val label = name.codePoints().toArray().joinToString { "U+%04X".format(it) }
            assertEquals(name, SafeText.capMarks(name), label)
            assertNull(ReceiverName.problem(name), label)
            assertEquals(name, ClientName.display(name), label)
        }
    }

    @Test
    fun `the heaviest real stacks keep every mark, and spacing marks are never counted`() {
        // Tibetan Sanskrit stack: HA + six subjoined letters and vowel signs, seven marks on one base.
        val tibetan = "\u0F67\u0F90\u0FB5\u0FA8\u0FB3\u0FBA\u0F71\u0F80"
        // Pointed Hebrew with cantillation: shin, qamats, dagesh, shin dot and three accents.
        val hebrew = "\u05E9\u05B8\u05BC\u05C1\u0591\u05A5\u05C4"
        for (name in listOf(tibetan, hebrew)) {
            assertEquals(name, SafeText.capMarks(name))
            assertNull(ReceiverName.problem(name))
        }
        // Spacing marks after a base are kept whatever their number; with no base they are dropped.
        val spacing = "\u0915" + "\u093E".repeat(12)
        assertEquals(spacing, SafeText.capMarks(spacing))
        assertEquals("\u0915", SafeText.capMarks("\u093E\u093E\u0915"))
    }
}
