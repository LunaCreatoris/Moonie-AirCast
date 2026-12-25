package fr.lunacreatoris.moonie.aircast.mirror

import android.os.Looper
import android.view.WindowManager
import fr.lunacreatoris.moonie.aircast.AppGraph
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.testing.FakeEngine
import org.junit.After
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import kotlin.test.assertEquals

/**
 * Breaker round 2 on [MirrorActivity]. Every test here reproduces a hole: it fails on the code as it stands and
 * describes what should happen.
 */
@RunWith(RobolectricTestRunner::class)
class Break2MirrorActivityTest {
    private val engine = FakeEngine()
    private val client = ClientInfo("Phone", "iPhone", null)
    private val newcomer = ClientInfo("Pad", "", null)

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

    // Hole: the engine publishes a prompt for a second client (PIN, Ask) in place of the stream under it, and
    // MirrorActivity keeps the screen on only for a published Mirroring. While the newcomer's question is
    // up, the stream still plays under it but FLAG_KEEP_SCREEN_ON is cleared: the TV's sleep or screen saver
    // timeout applies again, counted from the last key press, which may be long before.
    @Test
    fun `break2 the screen stays on while a prompt for a newcomer covers a mirror`() {
        val activity = Robolectric.buildActivity(MirrorActivity::class.java).setup().get()
        idle()
        engine.mutableState.value = ReceiverState.Mirroring(client, VideoCodec.H264, 1920, 1080)
        idle()
        engine.mutableState.value = ReceiverState.PinShown("1234", newcomer, 60, 0)
        idle()
        assertEquals(true, keepsScreenOn(activity), "the mirror still plays under the PIN")
    }
}
