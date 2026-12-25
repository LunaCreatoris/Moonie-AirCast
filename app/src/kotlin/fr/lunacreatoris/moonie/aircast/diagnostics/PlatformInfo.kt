package fr.lunacreatoris.moonie.aircast.diagnostics

import android.content.Context
import android.media.MediaCodecList
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.os.Build
import fr.lunacreatoris.moonie.aircast.core.ui.BoxInfo
import fr.lunacreatoris.moonie.aircast.core.ui.DecoderInfo
import fr.lunacreatoris.moonie.aircast.core.ui.DecoderKind
import fr.lunacreatoris.moonie.aircast.core.ui.LogLine
import fr.lunacreatoris.moonie.aircast.core.ui.NetworkLink
import fr.lunacreatoris.moonie.aircast.core.ui.PlatformDiagnostics

/** One decoder the system lists: the MIME type it decodes and whether it runs in hardware. */
data class CodecEntry(
    val mime: String,
    val hardware: Boolean,
)

/**
 * The platform's part of the Diagnostics screen: the box (build properties), its network link (connectivity
 * service) and the decoders the receiver uses (the codec list). The mapping is pure and tested; [read] does the
 * system calls.
 */
object PlatformInfo {
    /** The formats the receiver decodes, by MIME type, in the order the screen lists them. */
    val FORMATS: List<Pair<String, String>> =
        listOf(
            "video/avc" to "H.264",
            "video/hevc" to "H.265",
            "audio/mp4a-latm" to "AAC",
        )

    /** One chip per format with a decoder: hardware when any decoder of that format runs in hardware. */
    fun decoders(entries: List<CodecEntry>): List<DecoderInfo> =
        FORMATS.mapNotNull { (mime, format) ->
            val matching = entries.filter { it.mime.equals(mime, ignoreCase = true) }
            if (matching.isEmpty()) return@mapNotNull null
            val hardware = matching.any { it.hardware }
            DecoderInfo(format, if (hardware) DecoderKind.Hardware else DecoderKind.Software, video = mime.startsWith("video/"))
        }

    /** The link kind from the active network's transports; Ethernet wins over Wi-Fi when both are up. */
    fun link(
        ethernet: Boolean,
        wifi: Boolean,
    ): NetworkLink? =
        when {
            ethernet -> NetworkLink.Ethernet
            wifi -> NetworkLink.WiFi
            else -> null
        }

    /** Reads everything from the system, with [logs] as the recent lines. */
    fun read(
        context: Context,
        logs: List<LogLine>,
    ): PlatformDiagnostics =
        PlatformDiagnostics(
            box = BoxInfo(model = Build.MODEL.orEmpty(), androidRelease = Build.VERSION.RELEASE.orEmpty()),
            link = readLink(context),
            decoders = decoders(readCodecs()),
            logs = logs,
        )

    private fun readLink(context: Context): NetworkLink? {
        val cm = context.getSystemService(ConnectivityManager::class.java) ?: return null
        val caps = cm.getNetworkCapabilities(cm.activeNetwork) ?: return null
        return link(
            ethernet = caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET),
            wifi = caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI),
        )
    }

    private fun readCodecs(): List<CodecEntry> =
        runCatching {
            MediaCodecList(MediaCodecList.REGULAR_CODECS)
                .codecInfos
                .filter { !it.isEncoder && !it.isAlias }
                .flatMap { info -> info.supportedTypes.map { CodecEntry(it, info.isHardwareAccelerated && !info.isSoftwareOnly) } }
        }.getOrDefault(emptyList())
}
