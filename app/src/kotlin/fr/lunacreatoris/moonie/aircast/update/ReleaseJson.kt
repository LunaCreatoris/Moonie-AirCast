package fr.lunacreatoris.moonie.aircast.update

import fr.lunacreatoris.moonie.aircast.core.update.ReleaseFields
import org.json.JSONException
import org.json.JSONObject
import java.nio.ByteBuffer
import java.nio.charset.CharacterCodingException
import java.nio.charset.CodingErrorAction

/**
 * Reads the GitHub API's release answer into the one field the update check uses, `tag_name`, with the
 * platform's org.json (no added dependency). Anything but well-formed UTF-8 holding a JSON object reads as null;
 * a tag that is not a string reads as a null tag. Core validates the tag itself.
 */
object ReleaseJson {
    /**
     * The deepest nesting read. A release answer nests three levels; org.json parses recursively, so a hostile
     * answer of thousands of brackets would overflow the stack. It is refused before parsing ([shallow]); a stack
     * overflow in the parser is still caught, as a last line.
     */
    const val MAX_DEPTH = 32

    fun read(bytes: ByteArray): ReleaseFields? {
        val text = decodeUtf8(bytes) ?: return null
        if (!shallow(text)) return null
        val json = parse(text) ?: return null
        return ReleaseFields(tag = json.opt("tag_name") as? String)
    }

    /**
     * [text] as a JSON object, or null. [shallow] keeps deep answers away from the recursive parser; a stack
     * overflow is still caught here as a second line, since an Error would get past every caller and end the
     * process.
     */
    internal fun parse(text: String): JSONObject? =
        try {
            JSONObject(text)
        } catch (e: JSONException) {
            null
        } catch (e: StackOverflowError) {
            null
        }

    /** [bytes] as UTF-8, or null when they are not valid UTF-8 (no replacement character slips in). */
    private fun decodeUtf8(bytes: ByteArray): String? =
        try {
            Charsets.UTF_8
                .newDecoder()
                .onMalformedInput(CodingErrorAction.REPORT)
                .onUnmappableCharacter(CodingErrorAction.REPORT)
                .decode(ByteBuffer.wrap(bytes))
                .toString()
        } catch (e: CharacterCodingException) {
            null
        }

    /**
     * Whether [text] never nests objects or arrays deeper than [MAX_DEPTH], brackets inside strings left aside.
     * Android's org.json is laxer than JSON, and each laxity could hide brackets from this count, so each is refused:
     * - single-quoted strings and `/* */`, `//` and `#` comments: a single quote, a slash or a hash outside a
     *   double-quoted string;
     * - unquoted literals, which may hold a double quote (`x"` is one literal): a double quote that opens a string
     *   anywhere but after an opening bracket, a colon, a comma or whitespace;
     * - a string still open at the end, and a closing bracket with nothing open.
     * Plain JSON, which GitHub sends, has none of them.
     */
    internal fun shallow(text: String): Boolean {
        var depth = 0
        var inString = false
        var escaped = false
        var previous = ' '
        for (c in text) {
            if (inString) {
                when {
                    escaped -> escaped = false
                    c == '\\' -> escaped = true
                    c == '"' -> inString = false
                }
            } else {
                when (c) {
                    '"' -> if (previous in STRING_OPENERS) inString = true else return false
                    '{', '[' -> if (++depth > MAX_DEPTH) return false
                    '}', ']' -> if (--depth < 0) return false
                    '\'', '/', '#' -> return false
                }
            }
            previous = c
        }
        return !inString
    }

    /** What may stand right before a string in JSON: an opening bracket, a colon, a comma or JSON whitespace. */
    private const val STRING_OPENERS = "{[:, \t\n\r"
}
