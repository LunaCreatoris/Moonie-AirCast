package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.fake.FakeFixtures
import fr.lunacreatoris.moonie.aircast.core.fake.FakeScenario
import fr.lunacreatoris.moonie.aircast.core.ui.NoPictureUiState
import fr.lunacreatoris.moonie.aircast.core.ui.StreamReducers
import fr.lunacreatoris.moonie.aircast.ui.harness.GoldenHarness
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.StreamFixtures.HostileNames
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/** One golden per stream screen and state (ui/tests/goldens/stream-*.png). */
@RunWith(RobolectricTestRunner::class)
class StreamGoldensTest {
    @Test
    fun `home with access PIN`() =
        GoldenHarness.golden("stream-home-pin") { HomeScreen(StreamFixtures.home(AccessMode.PIN), onSettings = {}) }

    @Test
    fun `home with access Ask`() =
        GoldenHarness.golden("stream-home-ask") { HomeScreen(StreamFixtures.home(AccessMode.ASK), onSettings = {}) }

    @Test
    fun `home with access Open`() =
        GoldenHarness.golden("stream-home-open") { HomeScreen(StreamFixtures.home(AccessMode.OPEN), onSettings = {}) }

    @Test
    fun `home with a long receiver name`() =
        GoldenHarness.golden("stream-home-long-name") {
            HomeScreen(StreamFixtures.homeNamed(StreamFixtures.LONG_NAME), onSettings = {})
        }

    @Test
    fun `home when the engine failed`() =
        GoldenHarness.golden("stream-home-error") { HomeScreen(StreamFixtures.homeError(), onSettings = {}) }

    @Test
    fun `home with a newer version`() =
        GoldenHarness.golden("stream-home-update-available") {
            HomeScreen(StreamFixtures.home(AccessMode.PIN).copy(update = StreamFixtures.NEWER_VERSION), onSettings = {})
        }

    @Test
    fun `the update question over home`() =
        GoldenHarness.golden("stream-home-update-question") { UpdateQuestion(onAnswer = {}, onLater = {}) }

    @Test
    fun `the update question with Do not check focused`() =
        GoldenHarness.golden("stream-home-update-question-no-focused") {
            UpdateQuestion(onAnswer = {}, onLater = {}, yesFocused = false)
        }

    @Test
    fun `pin code on screen`() =
        GoldenHarness.golden("stream-pin") { PinOverlay(StreamFixtures.pin(), onCancel = {}) }

    @Test
    fun `pin after a wrong code`() =
        GoldenHarness.golden("stream-pin-wrong") { PinOverlay(StreamFixtures.pin(FakeScenario.WrongPin), onCancel = {}) }

    @Test
    fun `pin braked after too many wrong codes`() =
        GoldenHarness.golden("stream-pin-braked") {
            PinBrakedOverlay(StreamReducers.pinBraked(StreamFixtures.settings), onClose = {})
        }

    @Test
    fun `ask a new device`() =
        GoldenHarness.golden("stream-ask") {
            AskOverlay(StreamFixtures.ask(), StreamReducers.ASK_TIMEOUT_S, onDecide = { _, _ -> })
        }

    @Test
    fun `ask a device whose name stacks the most combining marks`() =
        GoldenHarness.golden("stream-ask-hostile-marks") {
            AskOverlay(StreamFixtures.ask(HostileNames.STACKED_MARKS), StreamReducers.ASK_TIMEOUT_S, onDecide = { _, _ -> })
        }

    @Test
    fun `ask a device whose name stacks the most combining marks below`() =
        GoldenHarness.golden("stream-ask-hostile-marks-below") {
            AskOverlay(StreamFixtures.ask(HostileNames.STACKED_MARKS_BELOW), StreamReducers.ASK_TIMEOUT_S, onDecide = { _, _ -> })
        }

    @Test
    fun `ask a device whose name fills an mDNS label with wide glyphs`() =
        GoldenHarness.golden("stream-ask-hostile-wide") {
            AskOverlay(StreamFixtures.ask(HostileNames.WIDE), StreamReducers.ASK_TIMEOUT_S, onDecide = { _, _ -> })
        }

    @Test
    fun `ask a device with a right-to-left name`() =
        GoldenHarness.golden("stream-ask-hostile-rtl") {
            AskOverlay(StreamFixtures.ask(HostileNames.RTL), StreamReducers.ASK_TIMEOUT_S, onDecide = { _, _ -> })
        }

    @Test
    fun `connection lost`() =
        GoldenHarness.golden("stream-lost") {
            ConnectionLostScreen(StreamFixtures.lost(), StreamReducers.LOST_RETURN_S, onBackHome = {})
        }

    @Test
    fun `no picture yet from a named device`() =
        GoldenHarness.golden("stream-no-picture") {
            NoPictureCard(NoPictureUiState(FakeFixtures.MAC.name), onRestart = {}, onDismiss = {})
        }

    @Test
    fun `connection lost from a device whose name stacks the most combining marks`() =
        GoldenHarness.golden("stream-lost-hostile-marks") {
            ConnectionLostScreen(StreamFixtures.lost(HostileNames.STACKED_MARKS), StreamReducers.LOST_RETURN_S, onBackHome = {})
        }

    @Test
    fun `connection lost from a device whose name stacks the most combining marks below`() =
        GoldenHarness.golden("stream-lost-hostile-marks-below") {
            ConnectionLostScreen(StreamFixtures.lost(HostileNames.STACKED_MARKS_BELOW), StreamReducers.LOST_RETURN_S, onBackHome = {})
        }

    @Test
    fun `no picture yet from a device whose name stacks the most combining marks below`() =
        GoldenHarness.golden("stream-no-picture-hostile-marks-below") {
            NoPictureCard(StreamFixtures.noPicture(HostileNames.STACKED_MARKS_BELOW), onRestart = {}, onDismiss = {})
        }

    @Test
    fun `no picture yet from a device whose name stacks the most combining marks`() =
        GoldenHarness.golden("stream-no-picture-hostile-marks") {
            NoPictureCard(StreamFixtures.noPicture(HostileNames.STACKED_MARKS), onRestart = {}, onDismiss = {})
        }

    @Test
    fun `no picture yet from a device with no name`() =
        GoldenHarness.golden("stream-no-picture-unnamed") {
            NoPictureCard(NoPictureUiState(""), onRestart = {}, onDismiss = {})
        }

    @Test
    fun `audio with cover art and progress`() =
        GoldenHarness.golden("stream-audio-with-art") {
            AudioScreen(StreamFixtures.audio(coverArt = true), progress = StreamFixtures.progress)
        }

    @Test
    fun `audio without cover art`() =
        GoldenHarness.golden("stream-audio-without-art") { AudioScreen(StreamFixtures.audio(coverArt = false)) }

    @Test
    fun `audio with the track progress reported by the client`() =
        GoldenHarness.golden("stream-audio-progress") { AudioScreen(StreamFixtures.audio(scenario = FakeScenario.AudioProgress)) }

    @Test
    fun `audio paused by the client`() =
        GoldenHarness.golden("stream-audio-paused") { AudioScreen(StreamFixtures.audio(scenario = FakeScenario.AudioPaused)) }
}
