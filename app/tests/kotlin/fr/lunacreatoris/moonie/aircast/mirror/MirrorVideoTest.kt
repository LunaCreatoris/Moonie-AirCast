package fr.lunacreatoris.moonie.aircast.mirror

import android.view.SurfaceView
import androidx.activity.ComponentActivity
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.getBoundsInRoot
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.unit.DpRect
import androidx.compose.ui.unit.dp
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.testing.RegisterActivity
import org.junit.Rule
import org.junit.Test
import org.junit.rules.RuleChain
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import kotlin.test.assertEquals

/** The mirror's surface as [MirrorVideo] places it on the test screen (1920 x 1080 pixels, 2 pixels a dp). */
@RunWith(RobolectricTestRunner::class)
class MirrorVideoTest {
    private val compose = createAndroidComposeRule<ComponentActivity>()

    @get:Rule
    val rules: RuleChain = RuleChain.outerRule(RegisterActivity(ComponentActivity::class.java)).around(compose)

    private val client = ClientInfo("Phone", "iPhone", null)
    private var stream by mutableStateOf<ReceiverState?>(null)
    private var border by mutableStateOf(0)
    private lateinit var view: SurfaceView

    private fun show() {
        compose.setContent {
            MirrorVideo(view, stream, border)
        }
        compose.waitForIdle()
    }

    private fun bounds(): List<Int> {
        compose.waitForIdle()
        val location = IntArray(2)
        view.getLocationInWindow(location)
        return listOf(location[0], location[1], view.width, view.height)
    }

    @Test
    fun `the black ground fills the screen while the surface takes the picture's shape`() {
        view = SurfaceView(compose.activity)
        stream = ReceiverState.Mirroring(client, VideoCodec.H264, 498, 1080)
        show()
        assertEquals(DpRect(0.dp, 0.dp, 960.dp, 540.dp), compose.onNodeWithTag(ReceiverAppTags.MIRROR_GROUND).getBoundsInRoot())
        assertEquals(listOf(711, 0, 498, 1080), bounds())
    }

    @Test
    fun `the surface fills the screen when no mirror plays`() {
        view = SurfaceView(compose.activity)
        show()
        assertEquals(listOf(0, 0, 1920, 1080), bounds())
        stream = ReceiverState.Mirroring(client, VideoCodec.H264, 0, 0)
        assertEquals(listOf(0, 0, 1920, 1080), bounds())
    }

    @Test
    fun `a screen border keeps a share of the shorter side free on every side, live`() {
        view = SurfaceView(compose.activity)
        stream = ReceiverState.Mirroring(client, VideoCodec.H264, 1920, 1080)
        // 5 % of the 1080 pixel side: 54 pixels on every side.
        border = 50
        show()
        assertEquals(listOf(96, 54, 1728, 972), bounds())
        assertEquals(DpRect(0.dp, 0.dp, 960.dp, 540.dp), compose.onNodeWithTag(ReceiverAppTags.MIRROR_GROUND).getBoundsInRoot())
        // 0.5 %: 5 pixels; the picture keeps its shape in the 1910 x 1070 area.
        border = 5
        assertEquals(listOf(9, 5, 1902, 1070), bounds())
        border = 0
        assertEquals(listOf(0, 0, 1920, 1080), bounds())
    }

    @Test
    fun `a portrait mirror keeps its shape inside the screen border`() {
        view = SurfaceView(compose.activity)
        stream = ReceiverState.Mirroring(client, VideoCodec.H264, 498, 1080)
        border = 100
        show()
        // 108 pixels free above and below: the picture is 864 high and keeps its shape, centered.
        assertEquals(listOf(761, 108, 398, 864), bounds())
    }

    @Test
    fun `a screen border out of range is clamped to 10 percent`() {
        view = SurfaceView(compose.activity)
        stream = ReceiverState.Mirroring(client, VideoCodec.H264, 1920, 1080)
        border = 10_000
        show()
        // 108 pixels free on every side: the 16:9 picture is 864 high, centered in the 1704 pixel wide area.
        assertEquals(listOf(192, 108, 1536, 864), bounds())
    }
}
