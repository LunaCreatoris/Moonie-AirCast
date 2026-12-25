package fr.lunacreatoris.moonie.aircast.update

import fr.lunacreatoris.moonie.aircast.core.update.ReleaseFields
import fr.lunacreatoris.moonie.aircast.core.update.UpdateCheck
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** The release answer's reader: only `tag_name`, and only when it is a string in a well-formed UTF-8 object. */
@RunWith(RobolectricTestRunner::class)
class ReleaseJsonTest {
    private fun read(text: String) = ReleaseJson.read(text.toByteArray(Charsets.UTF_8))

    @Test
    fun `a release answer gives its tag`() {
        val answer =
            """{"tag_name":"v0.2.0","html_url":"https://github.com/LunaCreatoris/Moonie-AirCast/releases/tag/v0.2.0",""" +
                """"name":"0.2.0","assets":[{"name":"a.apk","size":1}],"draft":false}"""
        assertEquals(ReleaseFields("v0.2.0"), read(answer))
    }

    @Test
    fun `an object without a string tag gives a null tag`() {
        assertEquals(ReleaseFields(null), read("{}"))
        assertEquals(ReleaseFields(null), read("""{"tag_name":12}"""))
        assertEquals(ReleaseFields(null), read("""{"tag_name":["v1.0.0"]}"""))
        assertEquals(ReleaseFields(null), read("""{"tag_name":{"v":"1.0.0"}}"""))
        assertEquals(ReleaseFields(null), read("""{"tag_name":null}"""))
        assertEquals(ReleaseFields(null), read("""{"tag_name":true}"""))
    }

    @Test
    fun `html_url is never read, whatever it holds`() {
        assertEquals(ReleaseFields("v1.0.0"), read("""{"tag_name":"v1.0.0","html_url":"javascript:alert(1)"}"""))
        assertEquals(ReleaseFields("v1.0.0"), read("""{"tag_name":"v1.0.0","html_url":42}"""))
    }

    @Test
    fun `a duplicate key keeps the last value, which is still only a tag to validate`() {
        assertEquals(ReleaseFields("v9.9.9"), read("""{"tag_name":"v1.0.0","tag_name":"v9.9.9"}"""))
        assertEquals(ReleaseFields(null), read("""{"tag_name":"v1.0.0","tag_name":7}"""))
    }

    @Test
    fun `anything but a JSON object is unreadable`() {
        for (text in listOf("", " ", "[]", "\"v1.0.0\"", "12", "null", "{", "{\"tag_name\":", "<html></html>", "{'a':}")) {
            assertNull(read(text), "read as an object: <$text>")
        }
    }

    @Test
    fun `bytes that are not UTF-8 are unreadable`() {
        val prefix = """{"tag_name":"v1.0.0","name":"""".toByteArray()
        val suffix = "\"}".toByteArray()
        // A cut sequence, a byte UTF-8 never uses, and an encoded surrogate.
        val bad = listOf(byteArrayOf(0xC3.toByte()), byteArrayOf(0xFF.toByte()), byteArrayOf(0xED.toByte(), 0xA0.toByte(), 0x80.toByte()))
        for (bytes in bad) {
            assertNull(ReleaseJson.read(prefix + bytes + suffix))
        }
    }

    @Test
    fun `deep nesting is refused without a crash`() {
        assertNull(read("[".repeat(10_000)))
        assertNull(read("{\"a\":" + "[".repeat(10_000) + "]".repeat(10_000) + "}"))
        assertNull(read("{\"a\":" + "{\"b\":".repeat(10_000) + "1" + "}".repeat(10_001)))
    }

    @Test
    fun `nesting up to the limit is read, one level more is refused`() {
        fun nested(depth: Int) = "{\"tag_name\":\"v1.0.0\",\"a\":" + "[".repeat(depth - 1) + "]".repeat(depth - 1) + "}"
        assertEquals(ReleaseFields("v1.0.0"), read(nested(ReleaseJson.MAX_DEPTH)))
        assertNull(read(nested(ReleaseJson.MAX_DEPTH + 1)))
    }

    @Test
    fun `brackets inside strings do not count as nesting`() {
        val text = """{"tag_name":"v1.0.0","body":"${"[{".repeat(5_000)}\"\\"}"""
        assertEquals(ReleaseFields("v1.0.0"), read(text))
    }

    // org.json also reads single-quoted strings and skips /* */, // and # comments: brackets hidden in them must not
    // throw the depth count off, or a deep answer behind them reaches the recursive parser.
    private val deep = "[".repeat(50_000) + "]".repeat(50_000)
    private val closers = "}".repeat(50_000)

    @Test
    fun `brackets hidden in a single-quoted string do not lower the depth`() {
        assertNull(read("{\"tag_name\":\"v1.0.0\",\"a\":'$closers','b':$deep}"))
        assertNull(read("{'tag_name':'v1.0.0'}"))
    }

    @Test
    fun `brackets hidden in a comment do not lower the depth`() {
        assertNull(read("{\"tag_name\":\"v1.0.0\",/*$closers*/\"a\":$deep}"))
        assertNull(read("{\"tag_name\":\"v1.0.0\",//$closers\n\"a\":$deep}"))
        assertNull(read("{\"tag_name\":\"v1.0.0\",#$closers\n\"a\":$deep}"))
        assertNull(read("{\"tag_name\":\"v1.0.0\"/**/}"))
    }

    @Test
    fun `a closing bracket with nothing open is refused`() {
        assertNull(read("{\"tag_name\":\"v1.0.0\"}}"))
        assertNull(read("{\"tag_name\":\"v1.0.0\"}$closers{\"a\":$deep}"))
    }

    @Test
    fun `a stack overflow in the parser reads as unreadable`() {
        assertNull(ReleaseJson.parse("{\"a\":" + "[".repeat(200_000)))
    }

    // An unquoted literal (org.json reads `x"` as one) holding a double quote would make the count take what follows
    // for a string; so would an answer that ends inside a string.
    @Test
    fun `a double quote inside an unquoted literal does not hide the brackets after it`() {
        val text = "{\"tag_name\":\"v1.0.0\",\"a\":x\",\"b\":$deep}"
        assertFalse(ReleaseJson.shallow(text))
        assertNull(read(text))
        assertFalse(ReleaseJson.shallow("{\"tag_name\":\"v1.0.0\",\"a\":\"x\"\"" + "[".repeat(100) + "\"}"))
    }

    @Test
    fun `an answer that ends inside a string is refused before parsing`() {
        assertFalse(ReleaseJson.shallow("{\"tag_name\":\"v1.0.0\",\"a\":\"" + "[".repeat(100)))
        assertFalse(ReleaseJson.shallow("{\"tag_name\":\"v1.0.0\\\"}"))
    }

    @Test
    fun `a pretty-printed answer passes the depth count`() {
        val text = "{\n  \"tag_name\": \"v1.0.0\",\r\n\t\"assets\": [ { \"name\" : \"a.apk\" } ]\n}\n"
        assertTrue(ReleaseJson.shallow(text))
        assertEquals(ReleaseFields("v1.0.0"), read(text))
    }

    @Test
    fun `a GitHub release answer with quotes, slashes and hashes in its strings is read`() {
        val answer =
            """{"url":"https://api.github.com/repos/LunaCreatoris/Moonie-AirCast/releases/1","tag_name":"v0.3.0",""" +
                """"name":"0.3.0","draft":false,"prerelease":false,"author":{"login":"someone","id":1},""" +
                """"assets":[{"name":"moonie-aircast-release.apk","browser_download_url":"https://example.com/a.apk",""" +
                """"uploader":{"login":"someone"}}],"body":"## What's new\r\n- It's faster // really\r\n""" +
                """- /* not a comment */ #42 'quoted' [link](https://example.com/{x})\r\n\"done\" \\"}"""
        assertTrue(ReleaseJson.shallow(answer))
        assertEquals(ReleaseFields("v0.3.0"), read(answer))
    }

    @Test
    fun `a huge string under the limit is read`() {
        val body = "x".repeat(UpdateCheck.ANSWER_LIMIT - 100)
        assertEquals(ReleaseFields("v1.0.0"), read("""{"tag_name":"v1.0.0","body":"$body"}"""))
    }
}
