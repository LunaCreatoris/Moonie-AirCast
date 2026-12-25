package fr.lunacreatoris.moonie.aircast.ui.screens.controls

import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.fake.FakeEngine
import fr.lunacreatoris.moonie.aircast.core.fake.FakeScenario
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import fr.lunacreatoris.moonie.aircast.core.ui.StreamUiState
import fr.lunacreatoris.moonie.aircast.ui.harness.GoldenHarness
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.AudioScreen
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.StreamFixtures
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/** Every state of the nerd strip and the quick menu, over the mirrored picture's stand-in. */
@RunWith(RobolectricTestRunner::class)
class ControlsGoldensTest {
    private fun golden(name: String, content: @androidx.compose.runtime.Composable () -> Unit) =
        GoldenHarness.golden("controls-$name", content = content)

    @Test
    fun `nerd strip, video only`() = golden("nerd-video") {
        ControlsSamples.Overlay(nerd = ControlsSamples.nerd(ControlsSamples.videoStats))
    }

    @Test
    fun `nerd strip, video and audio`() = golden("nerd-video-audio") {
        ControlsSamples.Overlay(nerd = ControlsSamples.nerd(ControlsSamples.videoAudioStats))
    }

    @Test
    fun `nerd strip, low frame rate`() = golden("nerd-low-fps") {
        ControlsSamples.Overlay(nerd = ControlsSamples.nerd(ControlsSamples.lowFpsStats), history = ControlsSamples.lowHistory)
    }

    @Test
    fun `nerd strip over audio only`() = golden("nerd-audio-only") {
        val audio = FakeEngine(FakeScenario.AudioProgress).state.value
        ControlsSamples.Overlay(nerd = ControlsSamples.nerd(ControlsSamples.audioOnlyStats, audio)) {
            AudioScreen(Reducers.stream(audio, ReceiverSettings(), StreamFixtures.app).let { (it as StreamUiState.Audio).audio })
        }
    }

    @Test
    fun `menu closed shows the picture only`() = golden("menu-closed") {
        ControlsSamples.Overlay()
    }

    @Test
    fun `menu open on Disconnect`() = golden("menu-open-disconnect-focused") {
        ControlsSamples.Overlay(open = true)
    }

    @Test
    fun `menu on Restart`() = golden("menu-restart-focused") {
        ControlsSamples.Overlay(open = true, focus = QuickMenuItem.Restart)
    }

    @Test
    fun `menu with nerd mode focused and on`() = golden("menu-nerd-focused") {
        ControlsSamples.Overlay(
            nerd = ControlsSamples.nerd(ControlsSamples.videoAudioStats),
            menu = ControlsSamples.menu(nerd = true),
            open = true,
            focus = QuickMenuItem.Nerd,
        )
    }

    @Test
    fun `menu with mute on`() = golden("menu-mute-on") {
        ControlsSamples.Overlay(menu = ControlsSamples.menu(muted = true), open = true, focus = QuickMenuItem.Mute)
    }

    @Test
    fun `menu with the picture later`() = golden("menu-sync-negative") {
        ControlsSamples.Overlay(menu = ControlsSamples.menu(avOffsetMs = -120), open = true, focus = QuickMenuItem.AvSync)
    }

    @Test
    fun `menu in sync`() = golden("menu-sync-zero") {
        ControlsSamples.Overlay(menu = ControlsSamples.menu(avOffsetMs = 0), open = true, focus = QuickMenuItem.AvSync)
    }

    @Test
    fun `menu with the sound later`() = golden("menu-sync-positive") {
        ControlsSamples.Overlay(menu = ControlsSamples.menu(avOffsetMs = 80), open = true, focus = QuickMenuItem.AvSync)
    }

    @Test
    fun `menu with A V in edit mode`() = golden("menu-sync-editing") {
        ControlsSamples.Overlay(
            menu = ControlsSamples.menu(avOffsetMs = 80),
            open = true,
            focus = QuickMenuItem.AvSync,
            avEditing = true,
        )
    }
}
