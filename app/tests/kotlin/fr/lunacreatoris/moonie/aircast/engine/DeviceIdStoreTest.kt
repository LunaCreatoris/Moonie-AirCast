package fr.lunacreatoris.moonie.aircast.engine

import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.util.Random
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotEquals
import kotlin.test.assertTrue

class DeviceIdStoreTest {
    @get:Rule val folder = TemporaryFolder()

    @Test
    fun `a new id is a locally administered unicast MAC, kept across loads`() {
        val file = File(folder.root, DeviceIdStore.FILE_NAME)
        val first = DeviceIdStore(file, Random(1)).loadOrCreate()
        assertTrue(DeviceIdStore.isValid(first.value), first.value)
        assertEquals(first, DeviceIdStore(file, Random(2)).loadOrCreate())
        assertFalse(File(file.path + ".tmp").exists())
    }

    @Test
    fun `every generated id is valid`() {
        val random = Random(7)
        repeat(500) {
            val file = File(folder.root, "id-$it.txt")
            assertTrue(DeviceIdStore.isValid(DeviceIdStore(file, random).loadOrCreate().value))
        }
    }

    @Test
    fun `a corrupt file is replaced`() {
        val file = File(folder.root, DeviceIdStore.FILE_NAME).apply { writeText("not an id") }
        val id = DeviceIdStore(file, Random(3)).loadOrCreate()
        assertTrue(DeviceIdStore.isValid(id.value))
        assertEquals(id.value, file.readText().trim())
    }

    @Test
    fun `a kept id in upper case is read back in lower case`() {
        val file = File(folder.root, DeviceIdStore.FILE_NAME).apply { writeText("0A:11:22:33:44:55\n") }
        assertEquals("0a:11:22:33:44:55", DeviceIdStore(file).loadOrCreate().value)
    }

    @Test
    fun `validity checks the format and the address bits`() {
        assertTrue(DeviceIdStore.isValid("02:00:00:00:00:00"))
        assertFalse(DeviceIdStore.isValid("00:11:22:33:44:55"), "globally administered")
        assertFalse(DeviceIdStore.isValid("03:11:22:33:44:55"), "group address")
        assertFalse(DeviceIdStore.isValid("02:11:22:33:44"))
        assertFalse(DeviceIdStore.isValid("02-11-22-33-44-55"))
        assertFalse(DeviceIdStore.isValid(""))
        val a = DeviceIdStore(File(folder.root, "a"), Random(1)).loadOrCreate()
        val b = DeviceIdStore(File(folder.root, "b"), Random(2)).loadOrCreate()
        assertNotEquals(a, b)
    }
}
