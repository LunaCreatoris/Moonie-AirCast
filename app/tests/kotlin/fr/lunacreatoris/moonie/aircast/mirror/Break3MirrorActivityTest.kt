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
 * Breaker round 3 on the round 2 screen-on rule of [MirrorActivity] (the last state that was not a prompt).
 * Every test here reproduces a hole: it fails on the code as it stands and describes what should happen.
 */
@RunWith(RobolectricTestRunner::class)
class Break3MirrorActivityTest {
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

    // Hole (low): the state under the prompt is a local of each activity instance, starting at null. An activity
    // created (or recreated: a locale change, the launcher bringing it back after Back) while a newcomer's prompt
    // covers a running mirror only ever sees the prompt, so the screen is let to sleep under a mirror that plays,
    // until the prompt ends (up to the PIN's 60 s or the question's timeout, counted from the last key press).
    @Test
    fun `break3 an activity created under a newcomer's prompt over a mirror keeps the screen on`() {
        engine.mutableState.value = ReceiverState.Mirroring(client, VideoCodec.H264, 1920, 1080)
        val first = Robolectric.buildActivity(MirrorActivity::class.java).setup()
        idle()
        engine.mutableState.value = ReceiverState.PinShown("1234", newcomer, 60, 0)
        idle()
        assertEquals(true, keepsScreenOn(first.get()), "round 2: on under the prompt")
        val recreated = first.recreate()
        idle()
        assertEquals(true, keepsScreenOn(recreated.get()), "the mirror still plays under the PIN")
    }
}
