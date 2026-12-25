package fr.lunacreatoris.moonie.aircast.mirror

import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.SurfaceTexture
import android.os.Looper
import android.provider.Settings
import android.view.Surface
import android.view.SurfaceHolder
import android.view.WindowManager
import androidx.test.core.app.ApplicationProvider
import fr.lunacreatoris.moonie.aircast.AppGraph
import fr.lunacreatoris.moonie.aircast.TvName
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.service.ReceiverService
import fr.lunacreatoris.moonie.aircast.testing.FakeEngine
import org.junit.After
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import java.lang.reflect.Proxy
import kotlin.test.assertEquals
import kotlin.test.assertNotEquals
import fr.lunacreatoris.moonie.aircast.ui.R as UiR

@RunWith(RobolectricTestRunner::class)
class MirrorActivityTest {
    private val engine = FakeEngine()
    private val client = ClientInfo("Phone", "iPhone", null)

    @Before
    fun setUp() {
        AppGraph.engineFactory = { engine }
        AppGraph.settingsRepository = InMemorySettingsRepository()
    }

    @After
    fun tearDown() = AppGraph.reset()

    private fun idle() = shadowOf(Looper.getMainLooper()).idle()

    private fun keepsScreenOn(activity: MirrorActivity) =
        activity.window.attributes.flags and WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON != 0

    @Test
    fun `the screen stays on while mirroring, not after`() {
        val activity = Robolectric.buildActivity(MirrorActivity::class.java).setup().get()
        idle()
        assertEquals(false, keepsScreenOn(activity))
        engine.mutableState.value = ReceiverState.Mirroring(client, VideoCodec.H264, 1920, 1080)
        idle()
        assertEquals(true, keepsScreenOn(activity))
        engine.mutableState.value = ReceiverState.ConnectionLost(client, StopReason.WATCHDOG)
        idle()
        assertEquals(false, keepsScreenOn(activity))
    }

    @Test
    fun `the surface is handed to the engine and taken back`() {
        val controller = Robolectric.buildActivity(MirrorActivity::class.java).setup()
        val activity = controller.get()
        val surface = Surface(SurfaceTexture(1))
        val holder =
            Proxy.newProxyInstance(SurfaceHolder::class.java.classLoader, arrayOf(SurfaceHolder::class.java)) { _, method, _ ->
                if (method.name == "getSurface") surface else null
            } as SurfaceHolder
        activity.surfaceCreated(holder)
        activity.surfaceDestroyed(holder)
        assertEquals(listOf<Surface?>(surface, null), engine.surfaces.toList())
        controller.destroy()
        assertEquals(null, engine.surfaces.last())
    }

    @Test
    fun `opening the screen starts the receiver service`() {
        val activity = Robolectric.buildActivity(MirrorActivity::class.java).setup().get()
        assertEquals(ReceiverService::class.java.name, shadowOf(activity).nextStartedService.component?.className)
    }

    @Test
    fun `the activity is the TV launcher's entry, with the mark as icon and the banner`() {
        val app = ApplicationProvider.getApplicationContext<android.app.Application>()
        val launcher = Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LEANBACK_LAUNCHER).setPackage(app.packageName)
        val found = app.packageManager.queryIntentActivities(launcher, 0)
        assertEquals(listOf(MirrorActivity::class.java.name), found.map { it.activityInfo.name })
        val info = app.packageManager.getApplicationInfo(app.packageName, PackageManager.GET_META_DATA)
        assertEquals(UiR.drawable.aircast_mark, info.icon)
        assertEquals(UiR.drawable.aircast_banner, info.banner)
    }

    @Test
    fun `the ABI is read from the installed library folder, else the device's first ABI`() {
        assertEquals("arm64-v8a", MirrorActivity.abiOf("arm64", listOf("x86_64")))
        assertEquals("armeabi-v7a", MirrorActivity.abiOf("arm", emptyList()))
        assertEquals("x86_64", MirrorActivity.abiOf("x86_64", emptyList()))
        assertEquals("arm64-v8a", MirrorActivity.abiOf(null, listOf("arm64-v8a", "armeabi-v7a")))
        assertEquals("unknown", MirrorActivity.abiOf("lib", emptyList()))
        val app = ApplicationProvider.getApplicationContext<android.app.Application>()
        assertNotEquals("", MirrorActivity.appInfo(app).version)
    }

    @Test
    fun `the TV's own name is its device name, else its model`() {
        val app = ApplicationProvider.getApplicationContext<android.app.Application>()
        Settings.Global.putString(app.contentResolver, Settings.Global.DEVICE_NAME, "Living room TV")
        assertEquals("Living room TV", TvName.read(app))
        assertEquals("SHIELD", TvName.of("SHIELD", "SHIELD Android TV"))
        assertEquals("SHIELD Android TV", TvName.of("  ", "SHIELD Android TV"))
        assertEquals("SHIELD Android TV", TvName.of(null, "SHIELD Android TV"))
        assertEquals("", TvName.of(null, null))
    }

    @Test
    fun `the TV's name is read again when the activity resumes`() {
        var name = "SHIELD"
        AppGraph.tvNameReader = { name }
        val controller = Robolectric.buildActivity(MirrorActivity::class.java).setup()
        idle()
        assertEquals("SHIELD", AppGraph.tvName.value)
        name = "Living room TV"
        controller.pause().resume()
        idle()
        assertEquals("Living room TV", AppGraph.tvName.value)
    }
}
