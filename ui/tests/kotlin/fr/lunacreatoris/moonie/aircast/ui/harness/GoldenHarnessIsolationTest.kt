package fr.lunacreatoris.moonie.aircast.ui.harness

import androidx.compose.foundation.background
import androidx.compose.foundation.focusable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsFocusedAsState
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.toArgb
import org.junit.Assert.assertEquals
import org.junit.FixMethodOrder
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.junit.runner.RunWith
import org.junit.runners.MethodSorters
import org.robolectric.RobolectricTestRunner
import java.io.File
import javax.imageio.ImageIO

/**
 * A golden must not depend on the tests that ran before it in the same JVM. The first test leaves Compose's
 * main-thread dispatcher unable to dispatch (see [MainDispatcherLeak]); the next ones capture through the harness
 * and must still show what the effects of the content did before the capture. Methods run in name order.
 */
@FixMethodOrder(MethodSorters.NAME_ASCENDING)
@RunWith(RobolectricTestRunner::class)
class GoldenHarnessIsolationTest {
    @get:Rule
    val tmp = TemporaryFolder()

    @Test
    fun `a1 a previous test leaves the main dispatcher of Compose stuck`() = MainDispatcherLeak.leave()

    @Test
    fun `a2 effects of the content have run before the capture`() {
        var ran = false
        GoldenHarness.render(File(tmp.root, "effect.png")) { LaunchedEffect(Unit) { ran = true } }
        assertEquals(true, ran)
    }

    @Test
    fun `a3 a focus requested as the screen opens is in the image`() {
        val file = File(tmp.root, "focus.png")
        GoldenHarness.render(file) {
            val requester = remember { FocusRequester() }
            val interactions = remember { MutableInteractionSource() }
            val focused by interactions.collectIsFocusedAsState()
            LaunchedEffect(Unit) { requester.requestFocus() }
            Box(
                Modifier
                    .fillMaxSize()
                    .focusRequester(requester)
                    .focusable(interactionSource = interactions)
                    .background(if (focused) Color.Red else Color.Blue),
            )
        }
        val image = ImageIO.read(file)
        assertEquals(Color.Red.toArgb(), image.getRGB(image.width / 2, image.height / 2))
    }
}
