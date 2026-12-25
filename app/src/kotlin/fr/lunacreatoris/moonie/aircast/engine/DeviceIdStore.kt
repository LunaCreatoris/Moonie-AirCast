package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.DeviceId
import java.io.File
import java.security.SecureRandom
import java.util.Random

/**
 * The receiver's device id: a random locally administered unicast MAC address ("aa:bb:cc:dd:ee:ff"), kept in one
 * file under the app's files folder so that clients see the same receiver after a restart. This is the only
 * source of the id: the native engine receives it through nativeCreate.
 */
class DeviceIdStore(
    private val file: File,
    private val random: Random = SecureRandom(),
) {
    /** The kept id; a new one is made and saved (atomically) when the file is missing or invalid. */
    @Synchronized
    fun loadOrCreate(): DeviceId {
        val kept = runCatching { file.readText(Charsets.US_ASCII).trim() }.getOrNull()
        if (kept != null && isValid(kept)) return DeviceId(kept.lowercase())
        val id = generate()
        file.parentFile?.mkdirs()
        val tmp = File(file.path + ".tmp")
        tmp.writeText(id + "\n", Charsets.US_ASCII)
        if (!tmp.renameTo(file)) {
            file.delete()
            check(tmp.renameTo(file)) { "cannot save the device id to $file" }
        }
        return DeviceId(id)
    }

    private fun generate(): String {
        val bytes = ByteArray(6).also { random.nextBytes(it) }
        // Locally administered (bit 1 set), unicast (bit 0 clear).
        bytes[0] = ((bytes[0].toInt() or 0x02) and 0xFE.toInt()).toByte()
        return bytes.joinToString(":") { "%02x".format(it.toInt() and 0xFF) }
    }

    companion object {
        /** The file name under filesDir. */
        const val FILE_NAME = "device-id.txt"

        private val PATTERN = Regex("^[0-9a-fA-F]{2}(:[0-9a-fA-F]{2}){5}$")

        /** True for "xx:xx:xx:xx:xx:xx" in hex with the locally administered bit set and the group bit clear. */
        fun isValid(id: String): Boolean {
            if (!PATTERN.matches(id)) return false
            val first = id.substring(0, 2).toInt(16)
            return first and 0x02 != 0 && first and 0x01 == 0
        }
    }
}
