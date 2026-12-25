package fr.lunacreatoris.moonie.aircast.probe

import android.content.Context
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.os.Build
import android.provider.Settings
import fr.lunacreatoris.moonie.aircast.core.Capability
import fr.lunacreatoris.moonie.aircast.core.SafeText
import fr.lunacreatoris.moonie.aircast.nativebridge.NativeApi
import fr.lunacreatoris.moonie.aircast.nativebridge.abiOfNativeVersion
import org.json.JSONArray
import org.json.JSONObject

/**
 * The probe's answer: one JSON object (schema [SCHEMA]) the device tooling reads from logcat. Required keys:
 * probe, nonce, package, versionName, versionCode, nativeVersion, nativeAbi, sdkInt, overlayAllowed; extras:
 * supportedAbis, decoders, capabilities (and nativeError when the library did not load).
 */
object ProbeReport {
    const val SCHEMA = 1

    /** Longest answer in characters: one logcat line holds about 4000 bytes. Decoders are cut first. */
    const val MAX_LENGTH = 3800

    /** The decoders listed: H.264, H.265 and AAC (AAC-ELD is the AirPlay mirroring audio). */
    val MIMES = listOf("video/avc", "video/hevc", "audio/mp4a-latm")

    /** Longest nonce echoed back, in UTF-16 units; it is cut on a character boundary. */
    const val NONCE_MAX = 64

    /** One decoder line. [maxWidth] and [maxHeight] are 0 for audio; [aacEld] is null for video. */
    data class Decoder(
        val name: String,
        val mime: String,
        val hardware: Boolean,
        val maxWidth: Int,
        val maxHeight: Int,
        val aacEld: Boolean?,
    )

    fun build(
        context: Context,
        nonce: String,
        native: NativeApi,
        decoders: List<Decoder> = systemDecoders(),
    ): String {
        val loaded = native.load()
        val nativeVersion = if (loaded) runCatching { native.version() }.getOrNull() else null
        val capabilities = if (loaded) runCatching { Capability.fromBits(native.capabilities()) }.getOrDefault(emptySet()) else emptySet()
        val info = context.packageManager.getPackageInfo(context.packageName, 0)
        val json =
            JSONObject()
                .put("probe", SCHEMA)
                .put("nonce", SafeText.cutChars(nonce, NONCE_MAX))
                .put("package", context.packageName)
                .put("versionName", info.versionName ?: JSONObject.NULL)
                .put("versionCode", info.longVersionCode)
                .put("nativeVersion", nativeVersion ?: JSONObject.NULL)
                .put("nativeAbi", abiOfNativeVersion(nativeVersion) ?: JSONObject.NULL)
                .put("sdkInt", Build.VERSION.SDK_INT)
                .put("overlayAllowed", Settings.canDrawOverlays(context))
                .put("supportedAbis", JSONArray(Build.SUPPORTED_ABIS.toList()))
                .put("capabilities", JSONArray(capabilities.map { it.name }))
        if (!loaded) json.put("nativeError", "libaircast.so not loaded")
        var kept = decoders
        while (true) {
            json.put("decoders", JSONArray(kept.map { it.toJson() }))
            if (kept.size < decoders.size) json.put("decodersTruncated", true)
            val text = json.toString()
            if (text.length <= MAX_LENGTH || kept.isEmpty()) return text
            kept = kept.dropLast(1)
        }
    }

    private fun Decoder.toJson(): JSONObject =
        JSONObject()
            .put("name", name)
            .put("mime", mime)
            .put("hw", hardware)
            .apply {
                if (maxWidth > 0) put("maxW", maxWidth).put("maxH", maxHeight)
                if (aacEld != null) put("aacEld", aacEld)
            }

    /** The system's decoders for [MIMES]. */
    fun systemDecoders(): List<Decoder> =
        runCatching {
            MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos.filter { !it.isEncoder }.flatMap { codec ->
                codec.supportedTypes
                    .filter { type -> MIMES.any { it.equals(type, ignoreCase = true) } }
                    .mapNotNull { type -> runCatching { decoder(codec, type) }.getOrNull() }
            }
        }.getOrDefault(emptyList())

    private fun decoder(
        codec: MediaCodecInfo,
        type: String,
    ): Decoder {
        val caps = codec.getCapabilitiesForType(type)
        val video = caps.videoCapabilities
        val eld =
            if (type.startsWith("audio/")) {
                caps.profileLevels.any { it.profile == MediaCodecInfo.CodecProfileLevel.AACObjectELD }
            } else {
                null
            }
        return Decoder(
            name = codec.name,
            mime = type.lowercase(),
            hardware = codec.isHardwareAccelerated,
            maxWidth = video?.supportedWidths?.upper ?: 0,
            maxHeight = video?.supportedHeights?.upper ?: 0,
            aacEld = eld,
        )
    }
}
