package fr.lunacreatoris.moonie.aircast.ui.harness

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.v2.runComposeUiTest
import com.github.takahirom.roborazzi.ExperimentalRoborazziApi
import com.github.takahirom.roborazzi.RoborazziOptions
import com.github.takahirom.roborazzi.RoborazziTaskType
import com.github.takahirom.roborazzi.captureRoboImage
import com.github.takahirom.roborazzi.roborazziSystemPropertyTaskType
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.LocalCoverDecodeContext
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import org.robolectric.RuntimeEnvironment
import java.io.File
import kotlin.coroutines.EmptyCoroutineContext

/**
 * The goldens harness. Every screen test captures through [golden], so all goldens share one device (the TV
 * qualifier of tests/resources/robolectric.properties), one renderer (Robolectric native graphics, set by the
 * ui module's Gradle test options), the embedded fonts and the charter's ground colour behind the content.
 *
 * Determinism rules for callers: feed fixture state only (FakeEngine, ManualClock, fixed seeds), never the wall
 * clock, random values or the network; no running animation (show the end state); no text field caret.
 *
 * Settling: the content is composed by the Compose test environment, on its own test dispatcher and frame clock,
 * and captured once it is idle, so effects such as the initial focus request and the recomposition they cause are
 * always in the image. It never relies on the process-wide main-thread dispatcher of Compose (AndroidUiDispatcher),
 * which a previous test in the same JVM can leave unable to dispatch: Robolectric clears the main looper between
 * tests, and a callback that dispatcher had already posted is dropped while its "scheduled" flag stays set.
 *
 * Files: ui/tests/goldens/<name>.png, in English only (the default strings): the translations are covered by the
 * layout checks of [LocaleLayout], not by goldens. `just goldens` records them; `just goldens-check` records them
 * again and fails on any byte of difference with HEAD; `just goldens-stability` records twice and compares.
 */
@OptIn(ExperimentalRoborazziApi::class, ExperimentalTestApi::class)
object GoldenHarness {
    /** The TV every golden is rendered on. */
    const val QUALIFIERS: String = "w960dp-h540dp-land-television-xhdpi"

    /** Where goldens are written (the ui module's tests/goldens, passed by Gradle). */
    val goldensDir: File
        get() = File(System.getProperty("aircast.goldens") ?: "tests/goldens")

    /** Golden names: lowercase words joined by dashes, safe on every file system. */
    private val NAME = Regex("[a-z0-9]+(-[a-z0-9]+)*")

    /** The translations the layout checks run in: config/locales.txt, in file order, English excluded. */
    val locales: List<GoldenLocale>
        get() = GoldenLocale.parse(System.getProperty("aircast.locales").orEmpty())

    /**
     * Captures [content] as the English golden [name] (recorded by `just goldens`,
     * compared by `just goldens-check`).
     */
    fun golden(name: String, background: Color = AircastColors.Ground, content: @Composable () -> Unit) {
        require(NAME.matches(name)) { "golden name must be lowercase words joined by dashes: $name" }
        capture(File(goldensDir, "$name.png"), roborazziSystemPropertyTaskType(), background, content)
    }

    /**
     * Runs [block] with the device locale set to the resource [qualifier] (fr, pt-rBR, in...), then puts the
     * previous configuration back, whatever happens. Every activity the block starts reads its strings from that
     * locale's values folder.
     */
    fun <T> inLocale(qualifier: String, block: () -> T): T {
        val before = RuntimeEnvironment.getQualifiers()
        RuntimeEnvironment.setQualifiers("+$qualifier")
        try {
            return block()
        } finally {
            RuntimeEnvironment.setQualifiers(before)
        }
    }

    /** Renders [content] to a PNG file at [file], whatever the Roborazzi mode: the harness's own tests use it. */
    fun render(file: File, background: Color = AircastColors.Ground, content: @Composable () -> Unit) {
        capture(file, RoborazziTaskType.Record, background, content)
    }

    private fun capture(file: File, task: RoborazziTaskType, background: Color, content: @Composable () -> Unit) {
        if (!task.isEnabled()) return
        file.parentFile?.mkdirs()
        TvInput.useKeyMode()
        runComposeUiTest {
            setContent {
                // Covers decode where the effects run, not on a background thread: the capture waits for them.
                CompositionLocalProvider(LocalCoverDecodeContext provides EmptyCoroutineContext) {
                    TvInput.KeyMode {
                        AircastTheme {
                            Box(Modifier.fillMaxSize().background(background)) { content() }
                        }
                    }
                }
            }
            waitForIdle()
            onRoot().captureRoboImage(file, RoborazziOptions(taskType = task))
        }
    }
}
