package fr.lunacreatoris.moonie.aircast.mdns

import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import java.io.ByteArrayOutputStream
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** TXT records in DNS wire format, as the dns_sd shim builds them, into NsdServiceInfo attributes. */
@RunWith(RobolectricTestRunner::class)
class TxtRecordTest {
    private fun raw(vararg entries: ByteArray): ByteArray =
        ByteArrayOutputStream()
            .apply {
                entries.forEach {
                    write(it.size)
                    write(it)
                }
            }.toByteArray()

    private fun wire(vararg entries: String): ByteArray = raw(*entries.map { it.toByteArray(Charsets.UTF_8) }.toTypedArray())

    @Test
    fun `entries map in order, boolean keys get a null value, empty values stay empty`() {
        val attrs = TxtRecord.toAttributes(wire("deviceid=02:11:22:33:44:55", "features=0x5A7FFEE6", "flag", "empty="))
        assertEquals(listOf("deviceid", "features", "flag", "empty"), attrs.keys.toList())
        assertEquals("02:11:22:33:44:55", attrs["deviceid"])
        assertNull(attrs["flag"])
        assertEquals("", attrs["empty"])
    }

    @Test
    fun `the value may hold an equals sign and a repeated key keeps its first value`() {
        val attrs = TxtRecord.toAttributes(wire("pk=a=b", "pk=second"))
        assertEquals(mapOf<String, String?>("pk" to "a=b"), attrs)
    }

    @Test
    fun `an empty record and empty entries give no attribute`() {
        assertTrue(TxtRecord.toAttributes(ByteArray(0)).isEmpty())
        assertTrue(TxtRecord.toAttributes(byteArrayOf(0, 0)).isEmpty())
    }

    @Test
    fun `keys must be printable ASCII and not empty`() {
        assertFailsWith<TxtRecordException> { TxtRecord.toAttributes(wire("=v")) }
        assertFailsWith<TxtRecordException> { TxtRecord.toAttributes(wire("cl\u00e9=v")) }
        assertFailsWith<TxtRecordException> { TxtRecord.toAttributes(raw(byteArrayOf(0x01, '='.code.toByte(), 'v'.code.toByte()))) }
    }

    @Test
    fun `values must be valid UTF-8`() {
        assertEquals("caf\u00e9", TxtRecord.toAttributes(wire("n=caf\u00e9"))["n"])
        assertFailsWith<TxtRecordException> {
            TxtRecord.toAttributes(raw(byteArrayOf('n'.code.toByte(), '='.code.toByte(), 0xC3.toByte(), 0x28)))
        }
    }

    @Test
    fun `a truncated record is refused`() {
        assertFailsWith<TxtRecordException> { TxtRecord.toAttributes(byteArrayOf(10, 'a'.code.toByte())) }
    }

    @Test
    fun `each entry stays under 255 bytes`() {
        // key "k" + "=" + value: 254 bytes is the longest accepted entry.
        val longest = "k=" + "v".repeat(252)
        assertEquals(252, TxtRecord.toAttributes(wire(longest))["k"]!!.length)
        assertFailsWith<TxtRecordException> { TxtRecord.toAttributes(wire("k=" + "v".repeat(253))) }
    }

    @Test
    fun `the whole record stays under 1300 bytes`() {
        val entry = { i: Int -> "k$i=" + "v".repeat(96) } // 100 bytes each, 101 with its length byte
        val twelve = (0 until 12).map(entry).toTypedArray()
        assertEquals(12, TxtRecord.toAttributes(wire(*twelve)).size)
        val thirteen = (0 until 13).map(entry).toTypedArray()
        assertFailsWith<TxtRecordException> { TxtRecord.toAttributes(wire(*thirteen)) }
    }

    @Test
    fun `boolean keys count key + 2 bytes, as NsdServiceInfo counts them`() {
        val keys = { n: Int -> (0 until n).map { "flag%04d".format(it) }.toTypedArray() } // 8 bytes, counted 10
        val record = wire(*keys(129))
        assertEquals(129, TxtRecord.toAttributes(record).size)
        NsdAdvertiser.serviceInfo("Receiver", "_airplay._tcp", 7000, record)
        assertFailsWith<TxtRecordException> { TxtRecord.toAttributes(wire(*keys(130))) }
    }

    @Test
    fun `every accepted record is accepted by NsdServiceInfo too`() {
        val records =
            listOf(
                wire("k=" + "v".repeat(252)),
                wire(*(0 until 12).map { "k$it=" + "v".repeat(96) }.toTypedArray()),
                wire("deviceid=02:11:22:33:44:55", "flag", "srcvers=220.68"),
            )
        records.forEach { NsdAdvertiser.serviceInfo("Receiver", "_airplay._tcp", 7000, it) }
    }

    @Test
    fun `service info carries the name, type, port and attributes`() {
        val info = NsdAdvertiser.serviceInfo("02:11:22:33:44:55@Living room", "_raop._tcp", 7000, wire("tp=UDP", "flag"))
        assertEquals("02:11:22:33:44:55@Living room", info.serviceName)
        assertEquals(7000, info.port)
        assertTrue(info.serviceType.startsWith("_raop._tcp"))
        assertEquals("UDP", String(info.attributes["tp"]!!, Charsets.UTF_8))
        assertTrue(info.attributes.containsKey("flag"))
        assertFailsWith<IllegalArgumentException> { NsdAdvertiser.serviceInfo("x", "_raop._tcp", 0, wire()) }
    }

    private class FakeRegistrar : NsdRegistrar {
        val registered = mutableListOf<Pair<NsdServiceInfo, NsdManager.RegistrationListener>>()
        val unregistered = mutableListOf<NsdManager.RegistrationListener>()

        override fun register(
            info: NsdServiceInfo,
            listener: NsdManager.RegistrationListener,
        ) {
            registered += info to listener
        }

        override fun unregister(listener: NsdManager.RegistrationListener) {
            unregistered += listener
        }
    }

    @Test
    fun `the advertiser reports success, failure and a bad record`() {
        val registrar = FakeRegistrar()
        val advertiser = NsdAdvertiser(registrar)
        val results = mutableListOf<Pair<Int, Boolean>>()
        advertiser.register(1, "A", "_airplay._tcp", 7000, wire("a=1")) { results += 1 to it }
        advertiser.register(2, "A", "_raop._tcp", 7000, wire("b=2")) { results += 2 to it }
        advertiser.register(3, "A", "_raop._tcp", 7000, byteArrayOf(9)) { results += 3 to it }
        assertEquals(2, registrar.registered.size)
        val (info1, listener1) = registrar.registered[0]
        val (info2, listener2) = registrar.registered[1]
        listener1.onServiceRegistered(info1)
        listener2.onRegistrationFailed(info2, NsdManager.FAILURE_INTERNAL_ERROR)
        assertEquals(listOf(3 to false, 1 to true, 2 to false), results)
        advertiser.unregister(2)
        assertTrue(registrar.unregistered.isEmpty(), "a failed registration has nothing to withdraw")
        advertiser.unregister(1)
        assertEquals(listOf(listener1), registrar.unregistered)
        advertiser.register(4, "A", "_airplay._tcp", 7000, wire(*emptyArray<String>())) {}
        advertiser.unregisterAll()
        assertEquals(2, registrar.unregistered.size)
    }
}
