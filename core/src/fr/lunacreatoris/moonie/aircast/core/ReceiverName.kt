package fr.lunacreatoris.moonie.aircast.core

import java.util.Locale

/**
 * Character rules for text that comes from people or from the network and ends up in a receiver name, a log
 * line or a JSON answer. One place for them, so the rename screen, the settings file, the announced name and
 * the logs never disagree on what is safe.
 */
object SafeText {
    private val CONTROL = Character.CONTROL.toInt()
    private val FORMAT = Character.FORMAT.toInt()
    private val SURROGATE = Character.SURROGATE.toInt()
    private val LINE_SEPARATOR = Character.LINE_SEPARATOR.toInt()
    private val PARAGRAPH_SEPARATOR = Character.PARAGRAPH_SEPARATOR.toInt()

    /** Bidi embeddings and overrides (LRE, RLE, PDF, LRO, RLO): they reorder every character after them. */
    private val BIDI_EMBEDDINGS = 0x202A..0x202E

    /** Bidi isolates (LRI, RLI, FSI, PDI). */
    private val BIDI_ISOLATES = 0x2066..0x2069

    /** Letters that draw nothing: the Hangul fillers. */
    private val FILLERS = setOf(0x115F, 0x1160, 0x3164, 0xFFA0)

    /**
     * True for a code point that must never pass through as it is: C0 and C1 controls (NUL, line breaks, escape,
     * bell...), the Unicode line and paragraph separators, lone surrogates, and the bidi embeddings, overrides
     * and isolates, which could make a line read as something else.
     */
    fun isUnsafe(codePoint: Int): Boolean {
        val type = Character.getType(codePoint)
        return type == CONTROL ||
            type == SURROGATE ||
            type == LINE_SEPARATOR ||
            type == PARAGRAPH_SEPARATOR ||
            codePoint in BIDI_EMBEDDINGS ||
            codePoint in BIDI_ISOLATES
    }

    /**
     * Unicode's Default_Ignorable_Code_Point property (DerivedCoreProperties.txt, Unicode 15.1 and 16.0): code points
     * a renderer draws nothing for when it has no special use for them, such as the combining grapheme joiner,
     * variation selectors, Mongolian free variation selectors, Khmer inherent vowels, musical symbol formatting and
     * tags. The JDK exposes no such property, so the ranges are written out.
     */
    private val DEFAULT_IGNORABLE: List<IntRange> = listOf(
        0x00AD..0x00AD, 0x034F..0x034F, 0x061C..0x061C, 0x115F..0x1160, 0x17B4..0x17B5, 0x180B..0x180F,
        0x200B..0x200F, 0x202A..0x202E, 0x2060..0x206F, 0x3164..0x3164, 0xFE00..0xFE0F, 0xFEFF..0xFEFF,
        0xFFA0..0xFFA0, 0xFFF0..0xFFF8, 0x1BCA0..0x1BCA3, 0x1D173..0x1D17A, 0xE0000..0xE0FFF,
    )

    /**
     * Symbols that are neither white space, format characters nor default-ignorable, yet draw nothing: the Braille
     * pattern blank (U+2800, an empty cell) and the musical symbol null notehead (U+1D159). The other blank-drawing
     * code points (the Hangul and Khitan fillers, the ideographic space, the invisible operators) are already caught
     * as white space, format characters, default-ignorable, [FILLERS] or combining marks.
     */
    private val BLANK_SYMBOLS = setOf(0x2800, 0x1D159)

    private val NON_SPACING_MARK = Character.NON_SPACING_MARK.toInt()
    private val ENCLOSING_MARK = Character.ENCLOSING_MARK.toInt()
    private val COMBINING_SPACING_MARK = Character.COMBINING_SPACING_MARK.toInt()

    /**
     * The most nonspacing and enclosing marks (Mn, Me) kept after one base character. Real orthographies stay well
     * under it: Vietnamese and Thai use two, Myanmar three, pointed Hebrew with cantillation up to six, and Tibetan
     * Sanskrit stacks up to seven. A "Zalgo" name stacks dozens; eight still keeps it within about a line.
     */
    const val MAX_MARKS_PER_BASE: Int = 8

    /** True for a combining mark (Mn, Mc, Me): it draws on the character before it, never on its own. */
    fun isCombiningMark(codePoint: Int): Boolean {
        val type = Character.getType(codePoint)
        return type == NON_SPACING_MARK || type == ENCLOSING_MARK || type == COMBINING_SPACING_MARK
    }

    /** True when [codePoint] is Default_Ignorable_Code_Point (see [DEFAULT_IGNORABLE]). */
    fun isDefaultIgnorable(codePoint: Int): Boolean = DEFAULT_IGNORABLE.any { codePoint in it }

    /**
     * True for a code point that shows nothing on its own: spaces, format characters (zero-width ones, joiners,
     * BOM), every default-ignorable code point (variation selectors, the combining grapheme joiner...), the
     * Hangul fillers and the [BLANK_SYMBOLS].
     */
    fun isInvisible(codePoint: Int): Boolean =
        Character.isWhitespace(codePoint) ||
            Character.isSpaceChar(codePoint) ||
            Character.getType(codePoint) == FORMAT ||
            isDefaultIgnorable(codePoint) ||
            codePoint in FILLERS ||
            codePoint in BLANK_SYMBOLS

    /** True when [text] holds at least one [isUnsafe] code point. */
    fun hasUnsafe(text: String): Boolean = text.codePoints().anyMatch(::isUnsafe)

    /**
     * True when [text] holds at least one character that is drawn on its own: combining marks alone do not count,
     * since with no base they only decorate what stands before the name.
     */
    fun hasVisible(text: String): Boolean =
        text.codePoints().anyMatch { !isInvisible(it) && !isUnsafe(it) && !isCombiningMark(it) }

    /**
     * [text] with at most [maxPerBase] nonspacing or enclosing marks after each base character (spacing marks are
     * not counted), and no combining mark with no base (at the
     * start, or after white space), so a name stacked with marks cannot draw over the lines above and below it.
     * Invisible code points (a joiner, a variation selector) are kept, neither counted nor starting a new base.
     */
    fun capMarks(text: String, maxPerBase: Int = MAX_MARKS_PER_BASE): String = buildString {
        var hasBase = false
        var marks = 0
        text.codePoints().forEach { cp ->
            when {
                Character.isWhitespace(cp) || Character.isSpaceChar(cp) -> {
                    appendCodePoint(cp)
                    hasBase = false
                    marks = 0
                }
                // Marks that draw nothing (variation selectors, the grapheme joiner) are kept and not counted.
                isInvisible(cp) || isUnsafe(cp) -> appendCodePoint(cp)
                // A spacing mark (Mc) takes its own room on the line, like a letter: kept after a base, not counted.
                Character.getType(cp) == COMBINING_SPACING_MARK -> if (hasBase) appendCodePoint(cp)
                isCombiningMark(cp) -> if (hasBase && marks < maxPerBase) {
                    appendCodePoint(cp)
                    marks++
                }
                else -> {
                    appendCodePoint(cp)
                    hasBase = true
                    marks = 0
                }
            }
        }
    }

    /**
     * [text] made safe for one log line: every [isUnsafe] code point is written as `\u{XXXX}`, so text from the
     * network can neither start a forged line nor reorder the rest of the line.
     */
    fun escape(text: String): String {
        if (!hasUnsafe(text)) return text
        return buildString {
            text.codePoints().forEach { cp ->
                if (isUnsafe(cp)) append(String.format(Locale.ROOT, "\\u{%04X}", cp)) else appendCodePoint(cp)
            }
        }
    }

    /** [text] with every [isUnsafe] code point replaced by a space. */
    fun replaceUnsafe(text: String): String {
        if (!hasUnsafe(text)) return text
        return buildString { text.codePoints().forEach { cp -> if (isUnsafe(cp)) append(' ') else appendCodePoint(cp) } }
    }

    /** The UTF-8 size of [text] in bytes. A lone surrogate counts as the one byte Java writes for it. */
    fun utf8Size(text: String): Int = text.codePoints().map(::utf8Size).sum()

    /** [text] cut to at most [maxBytes] UTF-8 bytes, never inside a character. */
    fun cutUtf8(
        text: String,
        maxBytes: Int,
    ): String {
        var bytes = 0
        var end = 0
        while (end < text.length) {
            val cp = text.codePointAt(end)
            bytes += utf8Size(cp)
            if (bytes > maxBytes) break
            end += Character.charCount(cp)
        }
        return text.substring(0, end)
    }

    /** [text] cut to at most [maxChars] UTF-16 units, never between the two halves of a surrogate pair. */
    fun cutChars(
        text: String,
        maxChars: Int,
    ): String {
        if (text.length <= maxChars) return text
        val end = if (maxChars > 0 && Character.isHighSurrogate(text[maxChars - 1]) && Character.isLowSurrogate(text[maxChars])) {
            maxChars - 1
        } else {
            maxChars.coerceAtLeast(0)
        }
        return text.substring(0, end)
    }

    private fun utf8Size(codePoint: Int): Int =
        when {
            Character.getType(codePoint) == SURROGATE -> 1
            codePoint < 0x80 -> 1
            codePoint < 0x800 -> 2
            codePoint < 0x10000 -> 3
            else -> 4
        }
}

/**
 * The receiver's name rules, shared by the rename screen, the settings file and the name the engine announces.
 * A name is one DNS label over mDNS ([ReceiverSettings.NAME_MAX_BYTES] UTF-8 bytes) and a C string in native
 * code, so it holds no NUL, no control character and at least one character that shows.
 */
object ReceiverName {
    /** The longest name in characters, as the rename screen says (the byte limit still applies on top). */
    const val MAX_CHARS: Int = 40

    /** Why a name cannot be used. */
    enum class Problem {
        /** Nothing that shows: empty, spaces only, or zero-width characters only. */
        Empty,

        /** Over [MAX_CHARS] characters or [ReceiverSettings.NAME_MAX_BYTES] UTF-8 bytes. */
        TooLong,

        /**
         * Holds a NUL, a control character, a line separator or a bidi override ([SafeText.isUnsafe]), or combining
         * marks with no base or stacked past [SafeText.MAX_MARKS_PER_BASE] ([SafeText.capMarks]).
         */
        Unsafe,
    }

    /** Why [name], trimmed, cannot be the receiver's name, or null when it can. */
    fun problem(name: String): Problem? {
        val trimmed = name.trim()
        return when {
            SafeText.hasUnsafe(trimmed) -> Problem.Unsafe
            !SafeText.hasVisible(trimmed) -> Problem.Empty
            SafeText.capMarks(trimmed) != trimmed -> Problem.Unsafe
            trimmed.codePointCount(0, trimmed.length) > MAX_CHARS -> Problem.TooLong
            SafeText.utf8Size(trimmed) > ReceiverSettings.NAME_MAX_BYTES -> Problem.TooLong
            else -> null
        }
    }

    /**
     * [raw] (a TV's own name, which the user never typed in Rename) made announceable: unsafe characters become
     * spaces, stacked combining marks are capped ([SafeText.capMarks]), the result is trimmed and cut to
     * [ReceiverSettings.NAME_MAX_BYTES] UTF-8 bytes on a character boundary, and [ReceiverSettings.DEFAULT_NAME]
     * stands in when nothing that shows is left. A name that passes [problem] comes back trimmed and otherwise
     * unchanged.
     */
    fun sanitize(raw: String): String {
        val capped = SafeText.capMarks(SafeText.replaceUnsafe(raw).trim())
        val cut = SafeText.cutUtf8(capped, ReceiverSettings.NAME_MAX_BYTES).trim()
        return if (SafeText.hasVisible(cut)) cut else ReceiverSettings.DEFAULT_NAME
    }
}

/**
 * A client's name as the screens show it. Any device on the network picks its own name, so it may hold line
 * breaks, controls or bidi overrides meant to grow or disguise a dialog: the UI model takes every client name
 * through [display] once, where it is built from the engine's state.
 */
object ClientName {
    /** The longest client name shown, in UTF-8 bytes: the size of an mDNS label, like the receiver's own name. */
    const val MAX_BYTES: Int = ReceiverSettings.NAME_MAX_BYTES

    /**
     * [raw] made safe to show: every [SafeText.isUnsafe] code point becomes a space, runs of white space collapse
     * to one, stacked combining marks are capped ([SafeText.capMarks]), the result is trimmed and cut to
     * [MAX_BYTES] UTF-8 bytes on a character boundary. Empty when nothing that shows is left, combining marks with
     * no base included (the screens then say "this device" or "Unnamed device").
     */
    fun display(raw: String): String {
        val collapsed = SafeText.capMarks(WHITE_SPACE.replace(SafeText.replaceUnsafe(raw), " ").trim())
        val cut = SafeText.cutUtf8(collapsed, MAX_BYTES).trim()
        return if (SafeText.hasVisible(cut)) cut else ""
    }

    private val WHITE_SPACE = Regex("\\s+")
}
