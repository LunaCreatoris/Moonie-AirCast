package fr.lunacreatoris.moonie.aircast.mdns

import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import java.io.ByteArrayOutputStream

/** Breaker tests: TXT records at NsdServiceInfo's limits. */
@RunWith(RobolectricTestRunner::class)
class BreakTxtRecordTest {
    private fun wire(entries: List<String>): ByteArray =
        ByteArrayOutputStream()
            .apply {
                entries.forEach {
                    val bytes = it.toByteArray(Charsets.UTF_8)
                    write(bytes.size)
                    write(bytes)
                }
            }.toByteArray()

    @Test
    fun `break many boolean keys pass the total check but not NsdServiceInfo`() {
        // Expected: every record TxtRecord accepts is accepted by NsdServiceInfo too (boolean keys count 2 extra bytes there).
        val txt = wire((0 until 125).map { "flag%05d".format(it) })
        val accepted = runCatching { TxtRecord.toAttributes(txt) }.isSuccess
        if (accepted) NsdAdvertiser.serviceInfo("Receiver", "_airplay._tcp", 7000, txt)
    }
}
