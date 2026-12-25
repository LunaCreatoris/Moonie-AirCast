package fr.lunacreatoris.moonie.aircast.core.ui

import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.PairedDevice
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.fake.FakeFixtures
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNull

class PairedDevicesReducerTest {
    private val now = 1_767_225_600L
    private val day = 86_400L
    private val thirty = ReceiverSettings(pairing = PairingExpiry.Days30)

    private fun device(expires: Long?, blocked: Boolean = false) =
        PairedDevice(DeviceId("d"), "iPhone", now - 100 * day, expires, blocked)

    @Test
    fun `last use is the expiry minus the pairing time`() {
        assertEquals(0, Reducers.lastUsedDaysAgo(device(now + 30 * day), thirty, now))
        assertEquals(12, Reducers.lastUsedDaysAgo(device(now + 18 * day), thirty, now))
        assertEquals(7, Reducers.lastUsedDaysAgo(device(now + 23 * day), ReceiverSettings(pairing = PairingExpiry.Days30), now))
        assertEquals(1, Reducers.lastUsedDaysAgo(device(now + 6 * day), ReceiverSettings(pairing = PairingExpiry.Days7), now))
    }

    @Test
    fun `part of a day counts as today, and the result never goes negative`() {
        assertEquals(0, Reducers.lastUsedDaysAgo(device(now + 30 * day - 3_600), thirty, now))
        assertEquals(0, Reducers.lastUsedDaysAgo(device(now + 40 * day), thirty, now))
    }

    @Test
    fun `last use is unknown when blocked, without expiry, or when pairings never expire`() {
        assertNull(Reducers.lastUsedDaysAgo(device(now + 30 * day, blocked = true), thirty, now))
        assertNull(Reducers.lastUsedDaysAgo(device(null), thirty, now))
        assertNull(Reducers.lastUsedDaysAgo(device(now + 30 * day), ReceiverSettings(pairing = PairingExpiry.Forever), now))
    }

    @Test
    fun `the mockup's devices read as on the mockup`() {
        val ui = Reducers.pairedDevices(FakeFixtures.pairedDevices(now), thirty, now)
        assertEquals(listOf(0, 12, null), ui.devices.map { it.lastUsedDaysAgo })
        assertEquals(
            listOf(DeviceStatus.Expires(30), DeviceStatus.Expires(18), DeviceStatus.Blocked),
            ui.devices.map { it.status },
        )
    }

    // Audit (low): a paired device's name is the name the client gave when it paired, stored as it came and read
    // back from the store, and the paired devices list shows it without ClientName.display, unlike every stream
    // screen. A name of line breaks shows as an empty row, and a bidi override reorders it, in the one list where
    // the viewer picks which device to forget or block.
    @Test
    fun `a paired device's name reaches the list cleaned of line breaks, controls and bidi overrides`() {
        val hostile = PairedDevice(DeviceId("d"), "\n".repeat(60) + "Evil\u202E\u0007Mac", now - day, now + 29 * day, false)
        val ui = Reducers.pairedDevices(listOf(hostile), thirty, now)
        assertEquals(listOf("Evil Mac"), ui.devices.map { it.name })
    }
}
