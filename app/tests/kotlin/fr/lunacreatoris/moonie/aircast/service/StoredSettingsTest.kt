package fr.lunacreatoris.moonie.aircast.service

import android.app.Application
import android.content.Intent
import android.os.Looper
import androidx.test.core.app.ApplicationProvider
import fr.lunacreatoris.moonie.aircast.AppGraph
import fr.lunacreatoris.moonie.aircast.settings.DataStoreSettingsRepository
import fr.lunacreatoris.moonie.aircast.testing.FakeEngine
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import kotlin.test.assertEquals
import kotlin.test.assertIs
import kotlin.test.assertNull
import kotlin.test.assertSame

/** The app runs on the DataStore settings: one store per process, changes reach the engine and survive a restart. */
@RunWith(RobolectricTestRunner::class)
class StoredSettingsTest {
    private val app: Application = ApplicationProvider.getApplicationContext()
    private val engine = FakeEngine()

    @Before
    fun setUp() {
        AppGraph.engineFactory = { engine }
    }

    @After
    fun tearDown() = AppGraph.reset()

    private fun idle() = shadowOf(Looper.getMainLooper()).idle()

    /** Runs the main looper until [done] holds (DataStore answers on its own threads), for at most 5 s. */
    private fun waitUntil(done: () -> Boolean) {
        val end = System.nanoTime() + 5_000_000_000L
        while (true) {
            idle()
            if (done() || System.nanoTime() > end) return
            Thread.sleep(10)
        }
    }

    /** Waits for the store to hold [name] (DataStore writes on its own threads). */
    private fun awaitName(name: String) = runBlocking { AppGraph.settings(app).settings.first { it.customName == name } }

    @Test
    fun `the app's settings are the DataStore file, opened once`() {
        val first = AppGraph.settings(app)
        assertIs<DataStoreSettingsRepository>(first)
        assertSame(first, AppGraph.settings(app))
    }

    @Test
    fun `settings survive a restart of the process`() {
        runBlocking { AppGraph.settings(app).update { it.copy(customName = "Kitchen", nerd = true) } }
        AppGraph.reset() // what a new process sees: a new store on the same file
        AppGraph.engineFactory = { engine }
        val reread = runBlocking { AppGraph.settings(app).settings.first() }
        assertEquals("Kitchen", reread.customName)
        assertEquals(true, reread.nerd)
    }

    @Test
    fun `the service starts the engine with the stored settings and applies each change`() {
        runBlocking { AppGraph.settings(app).update { it.copy(customName = "Den") } }
        Robolectric.buildService(ReceiverService::class.java).create()
        waitUntil { engine.started.isNotEmpty() }
        assertEquals("Den", engine.started.single().name)
        runBlocking { AppGraph.settings(app).update { it.copy(customName = "Kitchen") } }
        awaitName("Kitchen")
        waitUntil { engine.applied.isNotEmpty() }
        assertEquals("Kitchen", engine.applied.last().name)
    }

    @Test
    fun `boot reads start on boot from the stored file`() {
        runBlocking { AppGraph.settings(app).update { it.copy(startOnBoot = false) } }
        BootReceiver().onReceive(app, Intent(Intent.ACTION_BOOT_COMPLETED))
        assertNull(shadowOf(app).nextStartedService)
        assertEquals(false, runBlocking { AppGraph.settings(app).settings.first() }.startOnBoot)
    }
}
