package fr.lunacreatoris.moonie.aircast.service

import android.app.Application
import android.content.Intent
import androidx.test.core.app.ApplicationProvider
import fr.lunacreatoris.moonie.aircast.AppGraph
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import org.junit.After
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import kotlin.test.assertEquals
import kotlin.test.assertNull

@RunWith(RobolectricTestRunner::class)
class BootReceiverTest {
    private val app: Application = ApplicationProvider.getApplicationContext()

    @After
    fun tearDown() = AppGraph.reset()

    @Test
    fun `boot starts the receiver by default`() {
        BootReceiver().onReceive(app, Intent(Intent.ACTION_BOOT_COMPLETED))
        assertEquals(ReceiverService::class.java.name, shadowOf(app).nextStartedService?.component?.className)
    }

    @Test
    fun `boot does nothing when start on boot is off`() {
        AppGraph.settingsRepository = InMemorySettingsRepository(ReceiverSettings(startOnBoot = false))
        BootReceiver().onReceive(app, Intent(Intent.ACTION_BOOT_COMPLETED))
        assertNull(shadowOf(app).nextStartedService)
    }

    @Test
    fun `other actions are ignored`() {
        BootReceiver().onReceive(app, Intent(Intent.ACTION_SCREEN_ON))
        assertNull(shadowOf(app).nextStartedService)
    }

    @Test
    fun `the boot receiver is registered for BOOT_COMPLETED`() {
        val receivers = app.packageManager.queryBroadcastReceivers(Intent(Intent.ACTION_BOOT_COMPLETED).setPackage(app.packageName), 0)
        assertEquals(listOf(BootReceiver::class.java.name), receivers.map { it.activityInfo.name })
    }
}
