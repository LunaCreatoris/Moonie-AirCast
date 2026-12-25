package fr.lunacreatoris.moonie.aircast.ui.screens.controls

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import fr.lunacreatoris.moonie.aircast.core.AudioStats
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.StreamStats
import fr.lunacreatoris.moonie.aircast.core.fake.FakeFixtures
import fr.lunacreatoris.moonie.aircast.core.ui.NerdStripUiState
import fr.lunacreatoris.moonie.aircast.core.ui.QuickMenuUiState
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType

/** Fixture states of the in-stream controls, for their goldens and tests: constants only. */
object ControlsSamples {
    private val nerdOn = ReceiverSettings(nerd = true)

    /** The nerd strip mockup's stream: smooth 1080p H.264 with AAC-ELD audio. */
    val videoAudioStats: StreamStats = FakeFixtures.stats(avOffsetMs = 0)

    /** The same stream without audio. */
    val videoStats: StreamStats = videoAudioStats.copy(audio = null)

    /** A struggling stream: 42.3 fps, more drops, slower decoding, sound 40 ms later. */
    val lowFpsStats: StreamStats = StreamStats(
        video = videoAudioStats.video!!.copy(framesPerSecond = 42.3, bitrateKbps = 6_800, framesDropped = 27, decodeLatencyMs = 11.6),
        audio = AudioStats(codec = "AAC-ELD", sampleRate = 44_100, channels = 2, packetsDropped = 4, avOffsetMs = 40),
    )

    /** An Apple Music stream: ALAC, a small measured sync error, a few underruns. */
    val audioOnlyStats: StreamStats = StreamStats(
        video = null,
        audio = AudioStats(
            codec = "ALAC",
            sampleRate = 44_100,
            channels = 2,
            packetsDropped = 0,
            avOffsetMs = 0,
            syncErrorMs = 0.8,
            underruns = 2,
            latencyMs = 42.0,
        ),
    )

    /** The graph of the mockup: steady near 60 fps with one dip. */
    val smoothHistory: FpsHistory = FpsHistory.of(59.1, 59.8, 59.4, 30.2, 59.0, 60.0, 59.8, 59.8)

    /** The graph of a stream dropping below 50 fps. */
    val lowHistory: FpsHistory = FpsHistory.of(58.7, 55.2, 48.9, 44.0, 39.5, 41.8, 45.1, 42.3)

    /** The engine configuration of [settings] on a 1080p TV named after the fixtures' receiver. */
    fun config(settings: ReceiverSettings): ReceiverConfig = ReceiverConfig(
        name = settings.nameOn(FakeFixtures.RECEIVER_NAME),
        deviceId = FakeFixtures.RECEIVER_DEVICE_ID,
        access = settings.access,
        pairing = settings.pairing,
        takeover = settings.takeover,
        maxWidth = 1920,
        maxHeight = 1080,
        maxFps = settings.fps.fps,
        hevc = settings.hevc,
        avOffsetMs = settings.avOffsetMs,
    )

    fun nerd(stats: StreamStats): NerdStripUiState = Reducers.nerdStrip(nerdOn, stats)!!

    /** The strip for the stream in [state], as the app shapes it. */
    fun nerd(stats: StreamStats?, state: ReceiverState): NerdStripUiState = Reducers.nerdStrip(nerdOn, stats, state)!!

    fun menu(nerd: Boolean = false, muted: Boolean = false, avOffsetMs: Int = 0): QuickMenuUiState =
        Reducers.quickMenu(ReceiverSettings(nerd = nerd, avOffsetMs = avOffsetMs), muted)

    /**
     * The tone of the mirrored picture's stand-in: a mid grey, lighter than the raised panels and the veil, so the
     * goldens show the floating panels against a picture as they would over a real stream. A test colour only.
     */
    val PictureTone: Color = Color(0xFF45454A)

    /** The mirrored picture's stand-in: [PictureTone] with "Mirrored screen" centred. */
    @Composable
    fun Picture() {
        Box(Modifier.fillMaxSize().background(PictureTone), contentAlignment = Alignment.Center) {
            AircastText("Mirrored screen", style = AircastType.Body, color = AircastColors.InkSoft)
        }
    }

    /** The layer over the picture (or over [under]), with no-op callbacks. */
    @Composable
    fun Overlay(
        nerd: NerdStripUiState? = null,
        history: FpsHistory = smoothHistory,
        menu: QuickMenuUiState = menu(),
        open: Boolean = false,
        focus: QuickMenuItem = QuickMenuItem.Disconnect,
        avEditing: Boolean = false,
        under: @Composable () -> Unit = { Picture() },
    ) {
        Box(Modifier.fillMaxSize()) {
            under()
            StreamControls(
                nerd = nerd,
                fpsHistory = history,
                menu = menu,
                menuOpen = open,
                onOpenMenu = {},
                onCloseMenu = {},
                onMenuKey = {},
                onDisconnect = {},
                onRestart = {},
                onToggleNerd = {},
                onToggleMute = {},
                onStepAvOffset = {},
                initialFocus = focus,
                initialAvEditing = avEditing,
            )
        }
    }
}
