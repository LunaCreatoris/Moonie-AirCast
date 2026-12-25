package fr.lunacreatoris.moonie.aircast.ui.harness

import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.ui.ExperimentalComposeUiApi
import androidx.compose.ui.input.InputMode
import androidx.compose.ui.platform.LocalInputModeManager
import androidx.test.platform.app.InstrumentationRegistry

/**
 * A TV has no touch screen: controls take the focus from the D-pad. Robolectric starts in touch mode, where
 * Compose gives clickable controls no focus, so every UI test and golden runs its content in key mode.
 */
object TvInput {
    /** Leaves touch mode for the views created next. */
    fun useKeyMode() {
        InstrumentationRegistry.getInstrumentation().setInTouchMode(false)
    }

    /** Puts the composition in key mode, then shows [content]. */
    @OptIn(ExperimentalComposeUiApi::class)
    @Composable
    fun KeyMode(content: @Composable () -> Unit) {
        val inputMode = LocalInputModeManager.current
        inputMode.requestInputMode(InputMode.Keyboard)
        LaunchedEffect(Unit) { inputMode.requestInputMode(InputMode.Keyboard) }
        content()
    }
}
