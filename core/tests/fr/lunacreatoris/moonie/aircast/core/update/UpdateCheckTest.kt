package fr.lunacreatoris.moonie.aircast.core.update

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

class UpdateCheckTest {
    private val day = UpdateCheck.INTERVAL_MS
    private val now = 1_767_225_600_000L

    // A reader standing in for the app's JSON reader: the body is the tag itself, "null" for no string tag.
    private val plain: (ByteArray) -> ReleaseFields? = { bytes ->
        val text = bytes.toString(Charsets.UTF_8)
        if (text == "malformed") null else ReleaseFields(text.takeIf { it != "null" })
    }

    private fun ok(body: String) = UpdateTransport.Response(200, body.toByteArray(Charsets.UTF_8))

    @Test
    fun `the constants name the public repository over HTTPS`() {
        assertEquals("LunaCreatoris/Moonie-AirCast", UpdateCheck.REPOSITORY)
        assertEquals("https://api.github.com/repos/LunaCreatoris/Moonie-AirCast/releases/latest", UpdateCheck.API_URL)
        assertEquals("https://github.com/LunaCreatoris/Moonie-AirCast/releases/", UpdateCheck.RELEASE_PAGE_PREFIX)
        assertEquals("https://github.com/LunaCreatoris/Moonie-AirCast/releases/latest", UpdateCheck.LATEST_RELEASE_PAGE)
        assertEquals(24L * 3600 * 1000, UpdateCheck.INTERVAL_MS)
        assertEquals(3600L * 1000, UpdateCheck.TICK_MS)
        assertEquals(10_000L, UpdateCheck.TIMEOUT_MS)
        assertEquals(1_048_576, UpdateCheck.ANSWER_LIMIT)
        assertEquals("Moonie-AirCast/0.1.0", UpdateCheck.userAgent("0.1.0"))
    }

    @Test
    fun `parse reads three plain number groups with an optional lowercase v`() {
        assertEquals(ReleaseVersion(1, 2, 3), ReleaseVersion.parse("v1.2.3"))
        assertEquals(ReleaseVersion(1, 2, 3), ReleaseVersion.parse("1.2.3"))
        assertEquals(ReleaseVersion(0, 10, 0), ReleaseVersion.parse("0.10.0"))
        assertEquals(ReleaseVersion(1, 2, 3), ReleaseVersion.parse("01.002.3"))
        assertEquals(ReleaseVersion(999_999_999, 0, 1), ReleaseVersion.parse("999999999.0.1"))
        assertEquals("1.2.3", ReleaseVersion(1, 2, 3).toString())
    }

    @Test
    fun `parse refuses everything else`() {
        val refused = listOf(
            "V1.2.3", "1.2", "1.2.3.4", "1..3", "", " 1.2.3", "1.2.3 ", "1.2.3-rc1", "+1.2.3", "1.2.3\n",
            "١.٢.٣", // Arabic-Indic digits
            "１.２.３", // fullwidth digits
            "1234567890.0.0", "v", "vv1.2.3", "1.2.", ".1.2", "1.-2.3", "1.2.3\u0000", "1,2,3", "1.2.a",
        )
        for (tag in refused) assertNull(ReleaseVersion.parse(tag), "refused: ${tag.map { it.code }}")
    }

    @Test
    fun `versions compare by major, then minor, then patch`() {
        val v = { s: String -> ReleaseVersion.parse(s)!! }
        assertTrue(v("2.0.0") > v("1.9.9"))
        assertTrue(v("1.3.0") > v("1.2.9"))
        assertTrue(v("1.2.4") > v("1.2.3"))
        assertTrue(v("0.10.0") > v("0.9.0"))
        assertEquals(0, v("1.2.3").compareTo(v("v1.2.3")))
        assertFalse(v("1.2.3") > v("1.2.3"))
    }

    @Test
    fun `a manual check is always due`() {
        for (asked in listOf(false, true)) for (enabled in listOf(false, true)) {
            for (last in listOf(null, now, now - day, now + day)) {
                assertTrue(UpdateCheck.isDue(UpdateTrigger.Manual, asked, enabled, last, now))
            }
        }
    }

    @Test
    fun `a launch check needs the answer and the switch, whatever the last check`() {
        for (last in listOf(null, now, now - 1, now - day, now + day)) {
            assertTrue(UpdateCheck.isDue(UpdateTrigger.Launch, asked = true, enabled = true, lastCheckEpochMs = last, nowEpochMs = now))
            assertFalse(UpdateCheck.isDue(UpdateTrigger.Launch, asked = true, enabled = false, lastCheckEpochMs = last, nowEpochMs = now))
            assertFalse(UpdateCheck.isDue(UpdateTrigger.Launch, asked = false, enabled = true, lastCheckEpochMs = last, nowEpochMs = now))
            assertFalse(UpdateCheck.isDue(UpdateTrigger.Launch, asked = false, enabled = false, lastCheckEpochMs = last, nowEpochMs = now))
        }
    }

    @Test
    fun `a timer check waits a full day since the last one`() {
        val cases = mapOf(
            null to true,
            now - (day - 60_000) to false, // 23 h 59
            now - day to true, // exactly 24 h
            now - day - 1 to true,
            now to false,
            now + 1 to true, // in the future: the wall clock went back, never silence the check for good
            now + day to true,
            -1L to true, // negative: unreadable, read as never checked
            Long.MIN_VALUE to true,
            Long.MAX_VALUE to true,
        )
        for ((last, due) in cases) {
            assertEquals(due, UpdateCheck.isDue(UpdateTrigger.Timer, asked = true, enabled = true, lastCheckEpochMs = last, nowEpochMs = now), "last $last")
            for ((asked, enabled) in listOf(false to true, true to false, false to false)) {
                assertFalse(UpdateCheck.isDue(UpdateTrigger.Timer, asked, enabled, last, now), "last $last asked $asked enabled $enabled")
            }
        }
    }

    @Test
    fun `a newer release is reported with its version only`() {
        assertEquals(UpdateOutcome.Newer("0.2.0"), UpdateCheck.outcome(ok("v0.2.0"), "0.1.0", plain))
        assertEquals(UpdateOutcome.Newer("1.0.0"), UpdateCheck.outcome(ok("1.0.0"), "0.9.9", plain))
        // Leading zeros read as numbers, and the version shown is the parsed one, never the server's text.
        assertEquals(UpdateOutcome.Newer("0.2.0"), UpdateCheck.outcome(ok("v00.02.00"), "0.1.0", plain))
    }

    @Test
    fun `the same or an older release is the latest`() {
        assertEquals(UpdateOutcome.Latest, UpdateCheck.outcome(ok("v0.1.0"), "0.1.0", plain))
        assertEquals(UpdateOutcome.Latest, UpdateCheck.outcome(ok("v0.0.9"), "0.1.0", plain))
    }

    @Test
    fun `no release published yet is the latest`() {
        assertEquals(UpdateOutcome.Latest, UpdateCheck.outcome(UpdateTransport.Response(404, ByteArray(0)), "0.1.0", plain))
        // The body of a 404 is never read.
        assertEquals(UpdateOutcome.Latest, UpdateCheck.outcome(UpdateTransport.Response(404, "v9.9.9".toByteArray()), "0.1.0", plain))
    }

    @Test
    fun `other statuses fail with their number`() {
        for (status in listOf(500, 503, 301, 302, 304, 401, 403, 201, 204)) {
            assertEquals(
                UpdateOutcome.Failed("HTTP $status"),
                UpdateCheck.outcome(UpdateTransport.Response(status, "v9.9.9".toByteArray()), "0.1.0", plain),
            )
        }
    }

    @Test
    fun `a transport failure keeps its reason`() {
        assertEquals(UpdateOutcome.Failed("timeout"), UpdateCheck.outcome(UpdateTransport.Failure("timeout"), "0.1.0", plain))
    }

    @Test
    fun `an answer over the limit fails before it is read`() {
        var read = false
        val spy: (ByteArray) -> ReleaseFields? = { read = true; ReleaseFields("v9.9.9") }
        val big = UpdateTransport.Response(200, ByteArray(UpdateCheck.ANSWER_LIMIT + 1))
        assertEquals(UpdateOutcome.Failed("answer too large"), UpdateCheck.outcome(big, "0.1.0", spy))
        assertFalse(read)
        val exact = UpdateTransport.Response(200, ByteArray(UpdateCheck.ANSWER_LIMIT))
        assertEquals(UpdateOutcome.Newer("9.9.9"), UpdateCheck.outcome(exact, "0.1.0", spy))
    }

    @Test
    fun `a malformed answer, a missing tag or a bad tag fail`() {
        assertEquals(UpdateOutcome.Failed("malformed answer"), UpdateCheck.outcome(ok("malformed"), "0.1.0", plain))
        assertEquals(UpdateOutcome.Failed("unreadable tag"), UpdateCheck.outcome(ok("null"), "0.1.0", plain))
        for (tag in listOf("", "latest", "v1.2", "1.2.3-beta", "١.٢.٣", "v1.2.3\r\nX: y")) {
            assertEquals(UpdateOutcome.Failed("unreadable tag"), UpdateCheck.outcome(ok(tag), "0.1.0", plain), tag)
        }
    }

    @Test
    fun `a running version that does not parse fails`() {
        for (running in listOf("0.1.0-debug", "", "dev", "0.1")) {
            assertEquals(UpdateOutcome.Failed("unreadable running version"), UpdateCheck.outcome(ok("v9.9.9"), running, plain), running)
        }
    }
}
