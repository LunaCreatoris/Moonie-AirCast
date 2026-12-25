package fr.lunacreatoris.moonie.aircast.service

import android.app.Application
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Looper
import androidx.test.core.app.ApplicationProvider
import fr.lunacreatoris.moonie.aircast.AppGraph
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.update.UpdateCheck
import fr.lunacreatoris.moonie.aircast.core.update.UpdateTransport
import fr.lunacreatoris.moonie.aircast.mirror.MirrorActivity
import fr.lunacreatoris.moonie.aircast.testing.FakeEngine
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import org.robolectric.shadows.ShadowSettings
import java.time.Duration
import java.util.concurrent.atomic.AtomicInteger
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

@RunWith(RobolectricTestRunner::class)
class ReceiverServiceTest {
    private val app: Application = ApplicationProvider.getApplicationContext()
    private val engine = FakeEngine()
    private val settings = InMemorySettingsRepository(ReceiverSettings(customName = "Den"))

    private var tvName = "SHIELD"

    @Before
    fun setUp() {
        AppGraph.engineFactory = { engine }
        AppGraph.settingsRepository = settings
        AppGraph.tvNameReader = { tvName }
    }

    @After
    fun tearDown() = AppGraph.reset()

    private fun idle() = shadowOf(Looper.getMainLooper()).idle()

    @Test
    fun `create starts the engine in the foreground with the multicast lock, and destroy stops both`() {
        val controller = Robolectric.buildService(ReceiverService::class.java).create()
        idle()
        val service = controller.get()
        assertEquals(1, engine.started.size)
        assertEquals("Den", engine.started[0].name)
        assertTrue(AppGraph.multicastLockHeld)
        val shadow = shadowOf(service)
        assertNotNull(shadow.lastForegroundNotification)
        assertEquals(ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE, service.foregroundServiceType)
        controller.destroy()
        assertEquals(1, engine.stops)
        assertFalse(AppGraph.multicastLockHeld)
        assertTrue(shadow.isForegroundStopped)
    }

    @Test
    fun `settings changes reach the running engine`() {
        Robolectric.buildService(ReceiverService::class.java).create()
        idle()
        runBlocking { settings.update { it.copy(customName = "Kitchen") } }
        idle()
        assertEquals(listOf("Kitchen"), engine.applied.map { it.name })
    }

    @Test
    fun `without a custom name the engine starts as the TV's own name`() {
        runBlocking { settings.update { it.copy(customName = null) } }
        Robolectric.buildService(ReceiverService::class.java).create()
        idle()
        assertEquals(listOf("SHIELD"), engine.started.map { it.name })
    }

    @Test
    fun `a TV renamed while the service runs is re-announced on the next start or resume`() {
        runBlocking { settings.update { it.copy(customName = null) } }
        val controller = Robolectric.buildService(ReceiverService::class.java).create()
        idle()
        tvName = "Living room TV"
        controller.startCommand(0, 2) // what the activity opening does
        idle()
        assertEquals(listOf("Living room TV"), engine.applied.map { it.name })
        AppGraph.refreshTvName(app) // what the activity resuming does: the same name again changes nothing
        idle()
        assertEquals(1, engine.applied.size)
    }

    @Test
    fun `a custom name stays when the TV is renamed`() {
        val controller = Robolectric.buildService(ReceiverService::class.java).create()
        idle()
        tvName = "Living room TV"
        controller.startCommand(0, 2)
        idle()
        assertEquals("Den", engine.started.single().name)
        assertEquals(emptyList<String>(), engine.applied.map { it.name })
    }

    @Test
    fun `going back to the TV's name announces the TV's name`() {
        Robolectric.buildService(ReceiverService::class.java).create()
        idle()
        runBlocking { settings.update { it.copy(customName = null) } }
        idle()
        assertEquals(listOf("SHIELD"), engine.applied.map { it.name })
    }

    @Test
    fun `the stop action stops the service`() {
        val controller = Robolectric.buildService(ReceiverService::class.java, Intent().setAction(ReceiverService.ACTION_STOP)).create()
        controller.startCommand(0, 1)
        assertTrue(shadowOf(controller.get()).isStoppedBySelf)
    }

    @Test
    fun `the mirror screen comes up on a PIN or a client when the overlay is allowed`() {
        ShadowSettings.setCanDrawOverlays(true)
        Robolectric.buildService(ReceiverService::class.java).create()
        idle()
        assertNull(shadowOf(app).nextStartedActivity)
        engine.mutableState.value = ReceiverState.PinShown("1234", ClientInfo("Phone", "", null), 60, 0)
        idle()
        assertEquals(MirrorActivity::class.java.name, shadowOf(app).nextStartedActivity.component?.className)
        engine.mutableEvents.tryEmit(EngineEvent.ClientConnected(ClientInfo("Phone", "", null)))
        idle()
        assertNotNull(shadowOf(app).nextStartedActivity)
    }

    @Test
    fun `without the overlay permission or with show on connect off nothing comes up`() {
        ShadowSettings.setCanDrawOverlays(false)
        Robolectric.buildService(ReceiverService::class.java).create()
        idle()
        engine.mutableState.value = ReceiverState.PinShown("1234", ClientInfo("Phone", "", null), 60, 0)
        idle()
        assertNull(shadowOf(app).nextStartedActivity)
        assertFalse(ReceiverService.shouldShowMirror(showOnConnect = false, overlayAllowed = true))
        assertFalse(ReceiverService.shouldShowMirror(showOnConnect = true, overlayAllowed = false))
        assertTrue(ReceiverService.shouldShowMirror(showOnConnect = true, overlayAllowed = true))
    }

    @Test
    fun `the screen comes up on an ask request and on a braked pairing too`() {
        ShadowSettings.setCanDrawOverlays(true)
        Robolectric.buildService(ReceiverService::class.java).create()
        idle()
        engine.mutableState.value = ReceiverState.AskPending(3, ClientInfo("Phone", "", null), 12_000)
        idle()
        assertEquals(MirrorActivity::class.java.name, shadowOf(app).nextStartedActivity.component?.className)
        engine.mutableState.value = ReceiverState.PinBraked(ClientInfo("Phone", "", null), null)
        idle()
        assertEquals(MirrorActivity::class.java.name, shadowOf(app).nextStartedActivity.component?.className)
    }

    @Test
    fun `what the engine does is logged for Diagnostics`() {
        Robolectric.buildService(ReceiverService::class.java).create()
        idle()
        engine.mutableEvents.tryEmit(EngineEvent.ClientConnected(ClientInfo("Phone", "", null)))
        engine.mutableState.value = ReceiverState.PinShown("1234", ClientInfo("Phone", "", null), 60, 0)
        idle()
        val lines =
            AppGraph.logs.lines.value
                .map { it.message }
        assertTrue("client: Phone connected" in lines, lines.toString())
        assertTrue("pin: new code shown for Phone" in lines, lines.toString())
    }

    @Test
    fun `the notification's small icon is the app's mark`() {
        val controller = Robolectric.buildService(ReceiverService::class.java).create()
        val notification = shadowOf(controller.get()).lastForegroundNotification
        assertEquals(fr.lunacreatoris.moonie.aircast.ui.R.drawable.aircast_mark, notification.smallIcon.resId)
    }

    @Test
    fun `start and stop helpers send the right intents`() {
        ReceiverService.start(app)
        assertEquals(ReceiverService::class.java.name, shadowOf(app).nextStartedService.component?.className)
        ReceiverService.stop(app)
        assertEquals(ReceiverService.ACTION_STOP, shadowOf(app).nextStartedService.action)
    }

    private fun answered(enabled: Boolean = true) =
        runBlocking { settings.update { it.copy(updateCheckAsked = true, updateCheck = enabled) } }

    /** Counts the update check's fetches; each one answers "no release yet". */
    private fun countFetches(): AtomicInteger {
        val count = AtomicInteger()
        AppGraph.updateFetch = { _ ->
            {
                count.incrementAndGet()
                UpdateTransport.Response(404, ByteArray(0))
            }
        }
        return count
    }

    private fun idleFor(ms: Long) = shadowOf(Looper.getMainLooper()).idleFor(Duration.ofMillis(ms))

    @Test
    fun `with the check on, the service checks once at start, then once a day on its hourly timer`() {
        val clock = ManualClock()
        AppGraph.clock = clock
        answered()
        val fetches = countFetches()
        Robolectric.buildService(ReceiverService::class.java).create()
        idle()
        assertEquals(1, fetches.get())
        // Hours go by: the timer ticks every hour, but a day has not passed yet.
        repeat(23) {
            clock.advanceMs(UpdateCheck.TICK_MS)
            idleFor(UpdateCheck.TICK_MS)
        }
        assertEquals(1, fetches.get())
        clock.advanceMs(UpdateCheck.TICK_MS)
        idleFor(UpdateCheck.TICK_MS)
        assertEquals(2, fetches.get())
    }

    @Test
    fun `a service created again in the same process does not check again`() {
        answered()
        val fetches = countFetches()
        Robolectric.buildService(ReceiverService::class.java).create().destroy()
        idle()
        Robolectric.buildService(ReceiverService::class.java).create()
        idle()
        assertEquals(1, fetches.get())
    }

    @Test
    fun `before the question is answered, and with the check off, nothing is fetched`() {
        val clock = ManualClock()
        AppGraph.clock = clock
        val fetches = countFetches()
        Robolectric.buildService(ReceiverService::class.java).create()
        idle()
        repeat(25) {
            clock.advanceMs(UpdateCheck.TICK_MS)
            idleFor(UpdateCheck.TICK_MS)
        }
        assertEquals(0, fetches.get())
        AppGraph.reset()
        setUp()
        AppGraph.clock = clock
        answered(enabled = false)
        val off = countFetches()
        Robolectric.buildService(ReceiverService::class.java).create()
        idle()
        repeat(25) {
            clock.advanceMs(UpdateCheck.TICK_MS)
            idleFor(UpdateCheck.TICK_MS)
        }
        assertEquals(0, off.get())
    }

    @Test
    fun `the timer stops with the service`() {
        val clock = ManualClock()
        AppGraph.clock = clock
        answered()
        val fetches = countFetches()
        val controller = Robolectric.buildService(ReceiverService::class.java).create()
        idle()
        controller.destroy()
        clock.advanceMs(UpdateCheck.INTERVAL_MS * 2)
        idleFor(UpdateCheck.INTERVAL_MS * 2)
        assertEquals(1, fetches.get())
    }
}
