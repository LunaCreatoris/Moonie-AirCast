package fr.lunacreatoris.moonie.aircast.core.fake

import fr.lunacreatoris.moonie.aircast.core.AudioMetadata
import fr.lunacreatoris.moonie.aircast.core.AudioStats
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.PairedDevice
import fr.lunacreatoris.moonie.aircast.core.StreamStats
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.VideoStats
import fr.lunacreatoris.moonie.aircast.core.ui.AudioProgress
import java.io.ByteArrayOutputStream
import java.util.zip.CRC32
import java.util.zip.Deflater
import kotlin.random.Random

/**
 * Fixed sample data for the fake engine: every value is a constant or comes from a seeded [Random], so two runs
 * with the same seed and clock produce the same states, byte for byte. Nothing here is real user data.
 */
object FakeFixtures {
    const val RECEIVER_NAME: String = "Living Room"
    const val ADDRESS: String = "192.0.2.42"
    const val APP_VERSION: String = "0.1.0"
    const val ABI: String = "arm64-v8a"
    const val NATIVE_VERSION: String = "aircast 0.1.0 \u00b7 UxPlay 1.73.7 \u00b7 OpenSSL 3.5.10 \u00b7 libplist 2.8.1 \u00b7 arm64-v8a"
    val RECEIVER_DEVICE_ID: DeviceId = DeviceId("02:00:00:ac:00:01")

    /** The PIN of the [FakeScenario.Pin] scenario, as on the approved mockup. */
    const val PIN: String = "4819"
    const val PIN_SECONDS_LEFT: Int = 52

    val MAC: ClientInfo = ClientInfo("MacBook Pro", "Mac15,7", DeviceId("mac-0001"))
    val PHONE: ClientInfo = ClientInfo("iPhone", "iPhone16,1", DeviceId("phone-0001"))

    const val ASK_REQUEST_ID: Int = 7

    val TRACK: AudioMetadata = AudioMetadata("Night Drive", "The Moonlight Band", "Low Tides")

    /** Where the fixture track stands: 1:24 of 3:41. */
    val TRACK_PROGRESS: AudioProgress = AudioProgress(positionMs = 84_000, durationMs = 221_000)

    private const val DAY_S: Long = 86_400L

    /** Live stats of a smooth 1080p H.264 stream with audio, as on the nerd strip mockup. */
    fun stats(avOffsetMs: Int): StreamStats = StreamStats(
        video = VideoStats(
            codec = VideoCodec.H264,
            width = 1920,
            height = 1080,
            framesPerSecond = 59.8,
            bitrateKbps = 12_400,
            framesDropped = 3,
            decodeLatencyMs = 4.1,
        ),
        audio = AudioStats(codec = "AAC-ELD", sampleRate = 44_100, channels = 2, packetsDropped = 0, avOffsetMs = avOffsetMs),
    )

    /** The three devices of the paired devices mockup: two active, one blocked. */
    fun pairedDevices(nowEpochS: Long): List<PairedDevice> = listOf(
        PairedDevice(DeviceId("phone-0001"), "iPhone", nowEpochS, nowEpochS + 30 * DAY_S, blocked = false),
        PairedDevice(DeviceId("mac-0001"), "MacBook Pro", nowEpochS - 12 * DAY_S, nowEpochS + 18 * DAY_S, blocked = false),
        PairedDevice(DeviceId("tablet-0001"), "iPad", nowEpochS - 40 * DAY_S, null, blocked = true),
    )

    private val DEVICE_KINDS = listOf("iPhone", "iPad", "MacBook Air", "MacBook Pro", "iMac", "Mac mini", "Apple TV")

    /** [count] paired devices drawn from [seed]: names, ages, expiries and blocks all follow the seed. */
    fun manyPairedDevices(nowEpochS: Long, seed: Long, count: Int = 14): List<PairedDevice> {
        val random = Random(seed)
        return List(count) { index ->
            val kind = DEVICE_KINDS[random.nextInt(DEVICE_KINDS.size)]
            val ageDays = random.nextInt(0, 30)
            val forever = random.nextInt(5) == 0
            PairedDevice(
                id = DeviceId("device-%04d".format(java.util.Locale.ROOT, index + 1)),
                name = "$kind ${index + 1}",
                pairedAtEpochS = nowEpochS - ageDays * DAY_S,
                expiresAtEpochS = if (forever) null else nowEpochS + (30 - ageDays) * DAY_S,
                blocked = random.nextInt(4) == 0,
            )
        }
    }

    /**
     * A cover image: a [size]x[size] PNG with a diagonal gradient in the charter's colours, encoded here so the
     * bytes never depend on a platform image codec.
     */
    fun coverArtPng(size: Int = 64): ByteArray {
        require(size in 1..1024)
        val from = intArrayOf(0x1b, 0x1f, 0x2a)
        val to = intArrayOf(0xf2, 0xd9, 0x8c)
        val raw = ByteArrayOutputStream()
        for (y in 0 until size) {
            raw.write(0) // filter: none
            for (x in 0 until size) {
                val t = (x + y).toDouble() / (2 * (size - 1)).coerceAtLeast(1)
                for (c in 0..2) raw.write((from[c] + (to[c] - from[c]) * t).toInt())
            }
        }
        val png = ByteArrayOutputStream()
        png.write(byteArrayOf(0x89.toByte(), 'P'.code.toByte(), 'N'.code.toByte(), 'G'.code.toByte(), 13, 10, 26, 10))
        val header = ByteArrayOutputStream().apply {
            writeInt(size)
            writeInt(size)
            write(8) // bit depth
            write(2) // colour type: RGB
            write(0) // compression
            write(0) // filter
            write(0) // interlace
        }
        png.chunk("IHDR", header.toByteArray())
        png.chunk("IDAT", deflate(raw.toByteArray()))
        png.chunk("IEND", ByteArray(0))
        return png.toByteArray()
    }

    private fun deflate(data: ByteArray): ByteArray {
        val deflater = Deflater(Deflater.BEST_COMPRESSION)
        try {
            deflater.setInput(data)
            deflater.finish()
            val out = ByteArrayOutputStream()
            val buffer = ByteArray(8192)
            while (!deflater.finished()) out.write(buffer, 0, deflater.deflate(buffer))
            return out.toByteArray()
        } finally {
            deflater.end()
        }
    }

    private fun ByteArrayOutputStream.writeInt(value: Int) {
        write(value ushr 24 and 0xff)
        write(value ushr 16 and 0xff)
        write(value ushr 8 and 0xff)
        write(value and 0xff)
    }

    private fun ByteArrayOutputStream.chunk(type: String, data: ByteArray) {
        val typeBytes = type.toByteArray(Charsets.US_ASCII)
        writeInt(data.size)
        write(typeBytes)
        write(data)
        val crc = CRC32().apply {
            update(typeBytes)
            update(data)
        }
        writeInt(crc.value.toInt())
    }
}
