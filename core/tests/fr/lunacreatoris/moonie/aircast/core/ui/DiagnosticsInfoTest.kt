package fr.lunacreatoris.moonie.aircast.core.ui

import fr.lunacreatoris.moonie.aircast.core.Capability
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.Diagnostics
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith

class DiagnosticsInfoTest {
    private val app = AppInfo("0.1.0", "arm64-v8a")

    private fun snapshot(registered: Boolean = true, lock: Boolean = true) = Diagnostics(
        appVersion = "0.1.0",
        nativeVersion = "n",
        deviceId = DeviceId("02:00:00:00:00:01"),
        address = "192.0.2.2",
        mdnsRegistered = registered,
        multicastLockHeld = lock,
        overlayPermission = true,
        capabilities = setOf(Capability.ASK),
        droppedEvents = 0,
    )

    @Test
    fun `without platform facts the diagnostics carry an empty platform part`() {
        assertEquals(PlatformDiagnostics(), Reducers.diagnostics(snapshot(), app).platform)
    }

    @Test
    fun `platform facts and logs pass through in the order given`() {
        val logs = listOf(
            LogLine(86_399, LogLevel.Info, "late"),
            LogLine(0, LogLevel.Warning, "after midnight"),
        )
        val platform = PlatformDiagnostics(
            box = BoxInfo("Box", "11"),
            link = NetworkLink.Ethernet,
            decoders = listOf(DecoderInfo("ALAC", DecoderKind.Bundled, video = false)),
            logs = logs,
        )
        val ui = Reducers.diagnostics(snapshot(), app, platform)
        assertEquals(platform, ui.platform)
        assertEquals(logs, ui.platform.logs)
    }

    @Test
    fun `discovery needs both the mDNS record and the multicast lock`() {
        assertEquals(Discovery.Announced, Reducers.diagnostics(snapshot(), app).discovery)
        assertEquals(Discovery.NoMulticast, Reducers.diagnostics(snapshot(lock = false), app).discovery)
        assertEquals(Discovery.NotAnnounced, Reducers.diagnostics(snapshot(registered = false), app).discovery)
        assertEquals(Discovery.NotAnnounced, Reducers.diagnostics(snapshot(false, false), app).discovery)
    }

    @Test
    fun `a log line's clock is HH MM SS`() {
        assertEquals("00:00:00", LogLine(0, LogLevel.Info, "").clock)
        assertEquals("19:02:11", LogLine(19 * 3600 + 2 * 60 + 11, LogLevel.Info, "").clock)
        assertEquals("23:59:59", LogLine(86_399, LogLevel.Info, "").clock)
    }

    @Test
    fun `a log line's time of day stays within one day`() {
        assertFailsWith<IllegalArgumentException> { LogLine(-1, LogLevel.Info, "") }
        assertFailsWith<IllegalArgumentException> { LogLine(86_400, LogLevel.Info, "") }
    }
}
