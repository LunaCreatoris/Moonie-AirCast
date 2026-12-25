package fr.lunacreatoris.moonie.aircast.mdns

import java.nio.ByteBuffer
import java.nio.charset.CharacterCodingException
import java.nio.charset.CodingErrorAction

/** A TXT record that cannot be published through NsdServiceInfo attributes. */
class TxtRecordException(
    message: String,
) : IllegalArgumentException(message)

/**
 * Turns a TXT record in DNS wire format (length-prefixed "key=value" entries, as the dns_sd shim builds it) into
 * NsdServiceInfo attributes, in order.
 *
 * NsdServiceInfo takes a key and a String value and checks the limits itself (it throws on a violation), so they
 * are checked here first, with a clear message: keys are printable ASCII without '=', each entry (key, '=',
 * value) is under [ENTRY_MAX] bytes and the whole record under [TOTAL_MAX] bytes, counted as NsdServiceInfo
 * counts it: key + value + 2 per attribute, a boolean key included (one byte more than it takes on the wire). Values must be valid UTF-8
 * (NsdServiceInfo encodes the String back to UTF-8, so other bytes would not survive). A key without '=' is a
 * boolean attribute (null value). A repeated key keeps its first value (RFC 6763, 6.4).
 */
object TxtRecord {
    /** NsdServiceInfo: key length + value length must be under 255. */
    const val ENTRY_MAX = 255

    /** NsdServiceInfo: the whole TXT record must be under 1300 bytes. */
    const val TOTAL_MAX = 1300

    fun toAttributes(txt: ByteArray): LinkedHashMap<String, String?> {
        val out = LinkedHashMap<String, String?>()
        var total = 0
        var i = 0
        while (i < txt.size) {
            val len = txt[i].toInt() and 0xFF
            if (i + 1 + len > txt.size) throw TxtRecordException("TXT entry at byte $i runs past the end of the record")
            val entry = txt.copyOfRange(i + 1, i + 1 + len)
            i += 1 + len
            if (len == 0) continue
            val eq = entry.indexOf('='.code.toByte())
            val keyBytes = if (eq < 0) entry else entry.copyOfRange(0, eq)
            if (keyBytes.isEmpty()) throw TxtRecordException("TXT entry with an empty key")
            if (keyBytes.any { it < 0x20 || it > 0x7E }) throw TxtRecordException("TXT key is not printable ASCII")
            val key = String(keyBytes, Charsets.US_ASCII)
            val value = if (eq < 0) null else decodeUtf8(entry.copyOfRange(eq + 1, entry.size), key)
            // NsdServiceInfo counts key + value bytes; the '=' makes the entry one byte longer on the wire.
            val entrySize = keyBytes.size + (value?.toByteArray(Charsets.UTF_8)?.size ?: 0) + (if (value != null) 1 else 0)
            if (entrySize >= ENTRY_MAX) throw TxtRecordException("TXT entry $key is $entrySize bytes, the limit is under $ENTRY_MAX")
            if (out.containsKey(key)) continue
            // NsdServiceInfo counts every attribute as key + value + 2 (length byte and '='), boolean keys too.
            total += keyBytes.size + (value?.toByteArray(Charsets.UTF_8)?.size ?: 0) + 2
            if (total >= TOTAL_MAX) throw TxtRecordException("TXT record is $total bytes or more, the limit is under $TOTAL_MAX")
            out[key] = value
        }
        return out
    }

    private fun decodeUtf8(
        bytes: ByteArray,
        key: String,
    ): String =
        try {
            Charsets.UTF_8
                .newDecoder()
                .onMalformedInput(CodingErrorAction.REPORT)
                .onUnmappableCharacter(CodingErrorAction.REPORT)
                .decode(ByteBuffer.wrap(bytes))
                .toString()
        } catch (e: CharacterCodingException) {
            throw TxtRecordException("TXT value of $key is not valid UTF-8")
        }
}
