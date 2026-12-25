package fr.lunacreatoris.moonie.aircast.ui.screens.info

import fr.lunacreatoris.moonie.aircast.core.Capability
import fr.lunacreatoris.moonie.aircast.core.Diagnostics
import fr.lunacreatoris.moonie.aircast.core.fake.FakeFixtures
import fr.lunacreatoris.moonie.aircast.core.ui.AppInfo
import fr.lunacreatoris.moonie.aircast.core.ui.BoxInfo
import fr.lunacreatoris.moonie.aircast.core.ui.DecoderInfo
import fr.lunacreatoris.moonie.aircast.core.ui.DecoderKind
import fr.lunacreatoris.moonie.aircast.core.ui.DiagnosticsUiState
import fr.lunacreatoris.moonie.aircast.core.ui.LogLevel
import fr.lunacreatoris.moonie.aircast.core.ui.LogLine
import fr.lunacreatoris.moonie.aircast.core.ui.NetworkLink
import fr.lunacreatoris.moonie.aircast.core.ui.PlatformDiagnostics
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers

/** Fixed data for the info screens' tests and goldens: no live address, time or device value. */
object InfoFixtures {
    private fun at(h: Int, m: Int, s: Int) = h * 3600 + m * 60 + s

    private fun info(h: Int, m: Int, s: Int, text: String) = LogLine(at(h, m, s), LogLevel.Info, text)

    /** Two sessions, the last as on the mockup (a pairing with one wrong code, a stream, a loss); longer than the panel. */
    val LOGS: List<LogLine> = listOf(
        info(18, 40, 2, "app: started on boot"),
        info(18, 40, 3, "settings: loaded, schema 1"),
        LogLine(at(18, 40, 3), LogLevel.Warning, "network: no link yet, waiting"),
        info(18, 40, 9, "network: Ethernet up, 192.0.2.42"),
        info(18, 40, 9, "receiver started, name \"Living Room\""),
        info(18, 40, 9, "mdns: announced _airplay._tcp, _raop._tcp"),
        info(18, 47, 31, "client: iPhone looked us up"),
        info(18, 47, 33, "pair: iPhone already paired"),
        info(18, 47, 34, "video: H.265 3840x2160 on hw decoder"),
        info(18, 47, 34, "audio: AAC-ELD 44100 Hz"),
        info(18, 58, 12, "video: client stopped"),
        info(18, 58, 12, "video: surface cleared"),
        info(18, 58, 12, "back to home"),
        info(19, 2, 9, "app: updated, restarting the receiver"),
        info(19, 2, 10, "app: 0.1.0 arm64-v8a, Android 11"),
        info(19, 2, 10, "settings: loaded, schema 1"),
        info(19, 2, 10, "network: Ethernet up, 192.0.2.42"),
        info(19, 2, 11, "decoders: H.264 hw, H.265 hw, AAC-ELD sw, AAC-LC sw"),
        info(19, 2, 11, "decoders: ALAC bundled"),
        info(19, 2, 11, "receiver started, name \"Living Room\""),
        info(19, 2, 11, "mdns: multicast lock held"),
        info(19, 2, 11, "mdns: announced _airplay._tcp, _raop._tcp"),
        info(19, 3, 2, "client: iPhone looked us up"),
        info(19, 3, 5, "pair: iPhone already paired"),
        info(19, 3, 5, "audio: AAC-ELD 44100 Hz"),
        info(19, 4, 47, "audio: client stopped"),
        info(19, 4, 47, "back to home"),
        info(19, 5, 40, "pair: MacBook Pro asks to pair"),
        info(19, 5, 40, "pin: new code shown"),
        LogLine(at(19, 5, 52), LogLevel.Warning, "pin: wrong code, new code shown"),
        info(19, 5, 58, "pair: MacBook Pro paired"),
        info(19, 6, 1, "video: H.264 1920x1080 on hw decoder"),
        info(19, 6, 1, "audio: AAC-ELD 44100 Hz"),
        info(19, 9, 14, "video: H.264 1280x720 on hw decoder"),
        info(19, 9, 20, "video: H.264 1920x1080 on hw decoder"),
        LogLine(at(19, 14, 3), LogLevel.Warning, "video: 12 frames dropped"),
        info(19, 18, 30, "audio: A/V offset 20 ms"),
        LogLine(at(19, 21, 37), LogLevel.Error, "stream: no frame for 5 s, connection lost"),
        info(19, 21, 37, "video: surface cleared"),
        info(19, 21, 42, "back to home"),
    )

    val PLATFORM: PlatformDiagnostics = PlatformDiagnostics(
        box = BoxInfo("SHIELD", "11"),
        link = NetworkLink.Ethernet,
        decoders = listOf(
            DecoderInfo("H.264", DecoderKind.Hardware, video = true),
            DecoderInfo("H.265", DecoderKind.Hardware, video = true),
            DecoderInfo("AAC-ELD", DecoderKind.Software, video = false),
            DecoderInfo("AAC-LC", DecoderKind.Software, video = false),
            DecoderInfo("ALAC", DecoderKind.Bundled, video = false),
        ),
        logs = LOGS,
    )

    private val snapshot = Diagnostics(
        appVersion = FakeFixtures.APP_VERSION,
        nativeVersion = FakeFixtures.NATIVE_VERSION,
        deviceId = FakeFixtures.RECEIVER_DEVICE_ID,
        address = FakeFixtures.ADDRESS,
        mdnsRegistered = true,
        multicastLockHeld = true,
        overlayPermission = true,
        capabilities = Capability.entries.toSet(),
        droppedEvents = 0,
    )

    private val app = AppInfo(FakeFixtures.APP_VERSION, FakeFixtures.ABI)

    /** Everything known and fine, as on the mockup. */
    val DIAGNOSTICS: DiagnosticsUiState = Reducers.diagnostics(snapshot, app, PLATFORM)

    /** The same, without the permission to draw over other apps. */
    val DIAGNOSTICS_OVERLAY_MISSING: DiagnosticsUiState =
        Reducers.diagnostics(snapshot.copy(overlayPermission = false), app, PLATFORM)
}
