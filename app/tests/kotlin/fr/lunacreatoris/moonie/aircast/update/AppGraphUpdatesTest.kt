package fr.lunacreatoris.moonie.aircast.update

import android.app.Application
import android.os.Looper
import androidx.test.core.app.ApplicationProvider
import fr.lunacreatoris.moonie.aircast.AppGraph
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ui.LogLevel
import fr.lunacreatoris.moonie.aircast.core.update.UpdateTransport
import org.junit.After
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import java.net.InetAddress
import java.net.ServerSocket
import kotlin.test.assertEquals
import kotlin.test.assertNotSame
import kotlin.test.assertSame
import kotlin.test.assertTrue

/** The process's update check as AppGraph wires it: one per process, the real reader, the Diagnostics log. */
@RunWith(RobolectricTestRunner::class)
class AppGraphUpdatesTest {
    private val app: Application = ApplicationProvider.getApplicationContext()

    @Before
    fun setUp() {
        AppGraph.settingsRepository = InMemorySettingsRepository(ReceiverSettings(updateCheckAsked = true, updateCheck = true))
    }

    @After
    fun tearDown() = AppGraph.reset()

    private fun lines() = AppGraph.logs.lines.value

    /** Runs the main looper until a line starting with [prefix] is logged (the fetch itself runs on the IO threads). */
    private fun awaitLine(prefix: String): String {
        val end = System.nanoTime() + 15_000_000_000L
        while (System.nanoTime() < end) {
            shadowOf(Looper.getMainLooper()).idle()
            lines().firstOrNull { it.message.startsWith(prefix) }?.let { return it.message }
            Thread.sleep(10)
        }
        error("no line starting with <$prefix> in ${lines()}")
    }

    @Test
    fun `the update check is made once per process, and again after a reset`() {
        val first = AppGraph.updates(app)
        assertSame(first, AppGraph.updates(app))
        AppGraph.reset()
        assertNotSame(first, AppGraph.updates(app))
    }

    @Test
    fun `a newer release is read with the app's reader and logged with its version only`() {
        AppGraph.updateFetch = { _ ->
            { UpdateTransport.Response(200, """{"tag_name":"v99.0.0","html_url":"https://example.com/x"}""".toByteArray()) }
        }
        val updates = AppGraph.updates(app)
        updates.checkNow()
        assertEquals("update check: version 99.0.0 is available", awaitLine("update check"))
        assertEquals("99.0.0", updates.status.value.available)
        assertTrue(lines().none { "example.com" in it.message })
        assertEquals(LogLevel.Info, lines().single { it.message.startsWith("update check") }.level)
    }

    @Test
    fun `a failed check's log line holds neither the address nor the host`() {
        val port = ServerSocket(0, 1, InetAddress.getLoopbackAddress()).use { it.localPort }
        AppGraph.updateFetch = { version -> UpdateFetcher(url = "http://127.0.0.1:$port/releases", version = version)::fetch }
        AppGraph.updates(app).checkNow()
        val line = awaitLine("update check")
        assertEquals("update check failed: ConnectException", line)
        assertTrue("127.0.0.1" !in line && "$port" !in line && "http" !in line)
    }

    @Test
    fun `the check sends the app's own version`() {
        var sent: String? = null
        AppGraph.updateFetch = { version ->
            sent = version
            { UpdateTransport.Response(404, ByteArray(0)) }
        }
        AppGraph.updates(app)
        assertEquals(app.packageManager.getPackageInfo(app.packageName, 0).versionName, sent)
    }
}
