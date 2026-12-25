package fr.lunacreatoris.moonie.aircast.ui.harness

import fr.lunacreatoris.moonie.aircast.ui.ComponentSamples
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import java.io.File
import java.nio.ByteBuffer

@RunWith(RobolectricTestRunner::class)
class GoldenHarnessTest {
    @get:Rule
    val tmp = TemporaryFolder()

    private fun pngSize(file: File): Pair<Int, Int> {
        val bytes = file.readBytes()
        val buffer = ByteBuffer.wrap(bytes, 16, 8)
        return buffer.int to buffer.int
    }

    @Test
    fun `components rows golden`() {
        GoldenHarness.golden("components-rows") { ComponentSamples.Rows() }
    }

    @Test
    fun `components controls golden`() {
        GoldenHarness.golden("components-controls") { ComponentSamples.Controls() }
    }

    @Test
    fun `components charter golden`() {
        GoldenHarness.golden("components-charter") { ComponentSamples.Charter() }
    }

    @Test
    fun `the same component renders to the same bytes twice`() {
        val first = File(tmp.root, "first.png")
        val second = File(tmp.root, "second.png")
        GoldenHarness.render(first) { ComponentSamples.Rows() }
        GoldenHarness.render(second) { ComponentSamples.Rows() }
        assertArrayEquals(first.readBytes(), second.readBytes())
    }

    @Test
    fun `goldens are rendered on the 1920 x 1080 TV`() {
        val file = File(tmp.root, "size.png")
        GoldenHarness.render(file) { ComponentSamples.Controls() }
        assertEquals(1920 to 1080, pngSize(file))
    }

    @Test
    fun `golden names must be file-system safe`() {
        for (bad in listOf("Upper", "with space", "a/b", "", "trailing-", "con:x")) {
            assertThrows(IllegalArgumentException::class.java) { GoldenHarness.golden(bad) {} }
        }
    }
}
