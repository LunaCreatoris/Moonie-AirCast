package fr.lunacreatoris.moonie.aircast.settings

import androidx.datastore.core.CorruptionException
import androidx.datastore.core.Serializer
import fr.lunacreatoris.moonie.aircast.core.ReceiverName
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import java.io.InputStream
import java.io.OutputStream

/**
 * [ReceiverSettings] on disk as plain UTF-8 text, one `key=value` line per field in a fixed order, so a file can
 * be read and diffed by eye and needs no code generator.
 *
 * Reading is forgiving field by field: a missing key, an unknown enum name, a number out of range or a line
 * without a key falls back to that field's default (or is skipped), and unknown keys are ignored (a newer build
 * may have written them). A stored `customName` the rename screen would refuse (ReceiverName.problem) reads as
 * no custom name, so the receiver follows the TV. Only a file that is not UTF-8 text, or holds no `key=value`
 * line at all, is corrupt: DataStore then replaces it with the defaults. An empty
 * file (the first start) gives the defaults. Files are migrated from their `schemaVersion` to
 * [ReceiverSettings.SCHEMA_VERSION] on read; version 1 is the first, so there is nothing to convert yet.
 *
 * `customName` is empty when the receiver follows the TV's own name. Unreleased builds stored a fixed `name`
 * instead; that key is now unknown and ignored, so such a file follows the TV (no migration: the app was never
 * released).
 */
object ReceiverSettingsSerializer : Serializer<ReceiverSettings> {
    override val defaultValue: ReceiverSettings get() = ReceiverSettings()

    override suspend fun readFrom(input: InputStream): ReceiverSettings = decode(input.readBytes())

    override suspend fun writeTo(t: ReceiverSettings, output: OutputStream) {
        output.write(encode(t))
    }

    /** The bytes written for [settings]. */
    fun encode(settings: ReceiverSettings): ByteArray {
        val lines = listOf(
            "schemaVersion" to ReceiverSettings.SCHEMA_VERSION.toString(),
            "customName" to escape(settings.customName.orEmpty()),
            "access" to settings.access.name,
            "pairing" to settings.pairing.name,
            "takeover" to settings.takeover.toString(),
            "resolution" to settings.resolution.name,
            "fps" to settings.fps.name,
            "hevc" to settings.hevc.toString(),
            "avOffsetMs" to settings.avOffsetMs.toString(),
            "screenBorderPermille" to settings.screenBorderPermille.toString(),
            "coverArt" to settings.coverArt.toString(),
            "nerd" to settings.nerd.toString(),
            "startOnBoot" to settings.startOnBoot.toString(),
            "showOnConnect" to settings.showOnConnect.toString(),
            "updateCheckAsked" to settings.updateCheckAsked.toString(),
            "updateCheck" to settings.updateCheck.toString(),
            "updateLastCheckEpochMs" to settings.updateLastCheckEpochMs?.toString().orEmpty(),
        )
        return lines.joinToString(separator = "") { (k, v) -> "$k=$v\n" }.toByteArray(Charsets.UTF_8)
    }

    /** The settings in [bytes]; throws [CorruptionException] when they are not settings text at all. */
    fun decode(bytes: ByteArray): ReceiverSettings {
        if (bytes.isEmpty()) return defaultValue
        val text = try {
            Charsets.UTF_8.newDecoder().decode(java.nio.ByteBuffer.wrap(bytes)).toString()
        } catch (e: java.nio.charset.CharacterCodingException) {
            throw CorruptionException("settings file is not UTF-8", e)
        }
        val values = HashMap<String, String>()
        var badLines = 0
        for (line in text.split('\n')) {
            val trimmed = line.removeSuffix("\r")
            if (trimmed.isBlank()) continue
            val eq = trimmed.indexOf('=')
            // A line without a key drops that line only; the other fields still read.
            if (eq <= 0) {
                badLines++
                continue
            }
            values[trimmed.substring(0, eq)] = trimmed.substring(eq + 1)
        }
        if (values.isEmpty() && badLines > 0) throw CorruptionException("settings file holds no key=value line")
        return migrate(values)
    }

    private fun migrate(values: Map<String, String>): ReceiverSettings {
        // Version 1 is the first schema: older or missing versions read as version 1. A later schema adds its
        // conversion here, from values of version n to version n + 1.
        val d = ReceiverSettings()
        return ReceiverSettings(
            schemaVersion = ReceiverSettings.SCHEMA_VERSION,
            customName = values["customName"]?.let(::unescape)?.takeIf { ReceiverName.problem(it) == null } ?: d.customName,
            access = enumOr(values["access"], d.access),
            pairing = enumOr(values["pairing"], d.pairing),
            takeover = boolOr(values["takeover"], d.takeover),
            resolution = enumOr(values["resolution"], d.resolution),
            fps = enumOr(values["fps"], d.fps),
            hevc = boolOr(values["hevc"], d.hevc),
            avOffsetMs = values["avOffsetMs"]?.toIntOrNull()
                ?.takeIf { it in ReceiverSettings.AV_OFFSET_RANGE_MS } ?: d.avOffsetMs,
            screenBorderPermille = values["screenBorderPermille"]?.toIntOrNull()
                ?.takeIf { it in ReceiverSettings.SCREEN_BORDER_RANGE_PERMILLE && it % ReceiverSettings.SCREEN_BORDER_STEP_PERMILLE == 0 }
                ?: d.screenBorderPermille,
            coverArt = boolOr(values["coverArt"], d.coverArt),
            nerd = boolOr(values["nerd"], d.nerd),
            startOnBoot = boolOr(values["startOnBoot"], d.startOnBoot),
            showOnConnect = boolOr(values["showOnConnect"], d.showOnConnect),
            updateCheckAsked = boolOr(values["updateCheckAsked"], d.updateCheckAsked),
            updateCheck = boolOr(values["updateCheck"], d.updateCheck),
            updateLastCheckEpochMs = epochMsOrNull(values["updateLastCheckEpochMs"]),
        )
    }

    /**
     * A stored time: ASCII digits only, so a sign, a space, a fraction or a number past [Long.MAX_VALUE] reads as
     * no time (the next automatic check is then due).
     */
    private fun epochMsOrNull(value: String?): Long? =
        value?.takeIf { v -> v.isNotEmpty() && v.all { it in '0'..'9' } }?.toLongOrNull()

    private inline fun <reified E : Enum<E>> enumOr(value: String?, default: E): E =
        enumValues<E>().firstOrNull { it.name == value } ?: default

    private fun boolOr(value: String?, default: Boolean): Boolean = when (value) {
        "true" -> true
        "false" -> false
        else -> default
    }

    /** Backslash, newline and carriage return escaped, so a name always stays on its line. */
    internal fun escape(value: String): String = buildString {
        for (c in value) {
            when (c) {
                '\\' -> append("\\\\")
                '\n' -> append("\\n")
                '\r' -> append("\\r")
                else -> append(c)
            }
        }
    }

    internal fun unescape(value: String): String = buildString {
        var i = 0
        while (i < value.length) {
            val c = value[i]
            if (c == '\\' && i + 1 < value.length) {
                when (value[i + 1]) {
                    'n' -> append('\n')
                    'r' -> append('\r')
                    else -> append(value[i + 1])
                }
                i += 2
            } else {
                append(c)
                i++
            }
        }
    }
}
