package fr.lunacreatoris.moonie.aircast.ui.harness

import androidx.compose.foundation.text.BasicTextField
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.performTextReplacement
import androidx.compose.ui.test.requestFocus
import org.junit.runner.Description
import org.junit.runners.model.Statement

/**
 * Reproduces what a UI test can leave behind for the next test of the same JVM: it ends with a text field focused
 * and just edited, so Compose's process-wide main-thread dispatcher (AndroidUiDispatcher.Main) has a callback
 * posted when the test ends. Robolectric clears the main looper between tests and drops that callback, but the
 * dispatcher keeps its "already scheduled" flags, so it never dispatches again in this JVM: every coroutine sent to
 * it, such as a LaunchedEffect of a composition that uses it, waits forever.
 *
 * Call it from a test that runs before the test that must survive it (JUnit's @FixMethodOrder).
 */
object MainDispatcherLeak {
    private const val FIELD = "main-dispatcher-leak-field"

    fun leave() {
        TvInput.useKeyMode()
        val compose = createComposeRule()
        val body = object : Statement() {
            override fun evaluate() {
                compose.setContent {
                    var text by remember { mutableStateOf("name") }
                    BasicTextField(text, { text = it }, Modifier.testTag(FIELD))
                }
                compose.onNodeWithTag(FIELD).requestFocus()
                compose.onNodeWithTag(FIELD).performTextReplacement("  ")
                compose.waitForIdle()
            }
        }
        compose.apply(body, Description.EMPTY).evaluate()
    }
}
