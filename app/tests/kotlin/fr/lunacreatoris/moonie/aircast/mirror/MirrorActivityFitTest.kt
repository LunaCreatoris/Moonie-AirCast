package fr.lunacreatoris.moonie.aircast.mirror

import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import fr.lunacreatoris.moonie.aircast.AppGraph
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.testing.FakeEngine
import fr.lunacreatoris.moonie.aircast.testing.RegisterActivity
import kotlinx.coroutines.runBlocking
import org.junit.Rule
import org.junit.Test
import org.junit.rules.ExternalResource
import org.junit.rules.RuleChain
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import kotlin.test.assertEquals

/**
 * The mirror's surface in [MirrorActivity] on the test screen (1920 x 1080 pixels): it keeps the mirrored picture's
 * shape, between black bars, and follows each new size the stream gets.
 */
@RunWith(RobolectricTestRunner::class)
class MirrorActivityFitTest {
    private val engine = FakeEngine()
    private val client = ClientInfo("Phone", "iPhone", null)
    private val repository = InMemorySettingsRepository()

    private val graph =
        object : ExternalResource() {
            override fun before() {
                AppGraph.engineFactory = { engine }
                AppGraph.settingsRepository = repository
            }

            override fun after() = AppGraph.reset()
        }

    private val compose = createAndroidComposeRule<MirrorActivity>()

    @get:Rule
    val rules: RuleChain = RuleChain.outerRule(graph).around(RegisterActivity(MirrorActivity::class.java)).around(compose)

    /** The mirror surface's place in the window: left, top, width, height. */
    private fun bounds(): List<Int> {
        compose.waitForIdle()
        val view = compose.activity.surfaceView
        val location = IntArray(2)
        view.getLocationInWindow(location)
        return listOf(location[0], location[1], view.width, view.height)
    }

    private fun show(state: ReceiverState) {
        compose.runOnUiThread { engine.mutableState.value = state }
    }

    @Test
    fun `a mirror keeps the picture's shape, centered between black bars, and follows a rotation`() {
        assertEquals(listOf(0, 0, 1920, 1080), bounds())
        // A phone in portrait: bars on the sides.
        show(ReceiverState.Mirroring(client, VideoCodec.H264, 498, 1080))
        assertEquals(listOf(711, 0, 498, 1080), bounds())
        // The phone turns mid-session: the stream's new size comes with its new configuration, bars above and below.
        show(ReceiverState.Mirroring(client, VideoCodec.H264, 1920, 886))
        assertEquals(listOf(0, 97, 1920, 886), bounds())
        show(ReceiverState.Mirroring(client, VideoCodec.H264, 1080, 1080))
        assertEquals(listOf(420, 0, 1080, 1080), bounds())
        show(ReceiverState.Mirroring(client, VideoCodec.H264, 1920, 1080))
        assertEquals(listOf(0, 0, 1920, 1080), bounds())
    }

    @Test
    fun `a prompt for a second client leaves the mirror's shape as it is`() {
        show(ReceiverState.Mirroring(client, VideoCodec.H264, 498, 1080))
        assertEquals(listOf(711, 0, 498, 1080), bounds())
        show(ReceiverState.PinShown("1234", ClientInfo("Tablet", "iPad", null), 60, 0))
        assertEquals(listOf(711, 0, 498, 1080), bounds())
    }

    @Test
    fun `once the mirror ends, the surface covers the screen again`() {
        show(ReceiverState.Mirroring(client, VideoCodec.H264, 498, 1080))
        assertEquals(listOf(711, 0, 498, 1080), bounds())
        show(ReceiverState.ConnectionLost(client, StopReason.WATCHDOG))
        assertEquals(listOf(0, 0, 1920, 1080), bounds())
    }

    @Test
    fun `the stored screen border shrinks the mirror, and a change applies while it plays`() {
        runBlocking { repository.update { it.copy(screenBorderPermille = 50) } }
        show(ReceiverState.Mirroring(client, VideoCodec.H264, 1920, 1080))
        assertEquals(listOf(96, 54, 1728, 972), bounds())
        runBlocking { repository.update { it.copy(screenBorderPermille = 0) } }
        assertEquals(listOf(0, 0, 1920, 1080), bounds())
    }
}
