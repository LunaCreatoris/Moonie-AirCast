package fr.lunacreatoris.moonie.aircast.mirror

import androidx.compose.foundation.background
import androidx.compose.foundation.focusGroup
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.ExperimentalComposeUiApi
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.testTag
import fr.lunacreatoris.moonie.aircast.core.Clock
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverEngine
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.SettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ui.AppInfo
import fr.lunacreatoris.moonie.aircast.core.ui.PlatformDiagnostics
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import fr.lunacreatoris.moonie.aircast.core.ui.StreamReducers
import fr.lunacreatoris.moonie.aircast.core.ui.StreamUiState
import fr.lunacreatoris.moonie.aircast.core.ui.UpdateStatus
import fr.lunacreatoris.moonie.aircast.core.update.UpdateController
import fr.lunacreatoris.moonie.aircast.engine.ScreenUnderPrompt
import fr.lunacreatoris.moonie.aircast.engine.StreamCounter
import fr.lunacreatoris.moonie.aircast.ui.nav.Destination
import fr.lunacreatoris.moonie.aircast.ui.nav.Navigator
import fr.lunacreatoris.moonie.aircast.ui.nav.rememberNavigator
import fr.lunacreatoris.moonie.aircast.ui.screens.controls.StreamControlsActions
import fr.lunacreatoris.moonie.aircast.ui.screens.controls.StreamControlsHost
import fr.lunacreatoris.moonie.aircast.ui.screens.controls.StreamControlsState
import fr.lunacreatoris.moonie.aircast.ui.screens.info.CreditsScreen
import fr.lunacreatoris.moonie.aircast.ui.screens.info.DiagnosticsScreen
import fr.lunacreatoris.moonie.aircast.ui.screens.info.LicenceRoute
import fr.lunacreatoris.moonie.aircast.ui.screens.info.ReleaseScreen
import fr.lunacreatoris.moonie.aircast.ui.screens.info.SourceScreen
import fr.lunacreatoris.moonie.aircast.ui.screens.settings.SettingsArea
import fr.lunacreatoris.moonie.aircast.ui.screens.settings.SettingsController
import fr.lunacreatoris.moonie.aircast.ui.screens.settings.isSettingsDestination
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.NoPictureCard
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.NoPictureState
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.PinBrakedOverlay
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.StreamCallbacks
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.StreamLayer
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.UpdateQuestion
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import kotlinx.coroutines.flow.StateFlow

/** What the app's screens run on: the engine, the stored settings, and the facts read from the platform. */
class ReceiverAppDeps(
    val engine: ReceiverEngine,
    val settings: SettingsRepository,
    /** Resolves settings for this device (its id, the display's size), as the engine runs them. */
    val toConfig: (ReceiverSettings) -> ReceiverConfig,
    val app: AppInfo,
    /** The TV's own name, then each rename of the TV: the receiver goes by it unless the user typed a name. */
    val tvName: StateFlow<String>,
    val clock: Clock,
    /** The box, its decoders and the recent logs, read when Diagnostics opens. */
    val platform: () -> PlatformDiagnostics,
    /** The stream's session as the process keeps it (the screen under a prompt, the session's mute). */
    val session: StreamSession = StreamSession(),
    /** The optional update check (its question, switch, Check now and newer version), or null for none (tests). */
    val updates: UpdateController? = null,
)

/** Test tags of the layers the host draws itself. */
object ReceiverAppTags {
    /** The black layer over the video whenever no picture plays. */
    const val BLACK = "receiver-black"

    /** The black ground around the mirror's surface, when the picture does not have the screen's shape. */
    const val MIRROR_GROUND = "receiver-mirror-ground"

    /** The ground under the settings and info screens. */
    const val PAGES = "receiver-pages"
}

/**
 * The whole app on one screen. Underneath, [video] (the mirror's surface) is always there, covered in black
 * whenever no picture plays. Over it, by the engine's state:
 * - while a client streams (mirroring or AirPlay audio), its stream screen (nothing for mirroring; the audio
 *   screen) and the in-stream controls over it (nerd strip, quick menu on OK);
 * - otherwise the open destination: Home and Connection lost, or a settings or info screen;
 * - the PIN, braked PIN and Ask overlays over whatever shows, so a request never waits unseen;
 * - "No picture yet" over Home or the stream when a connected client's picture does not come (Restart there and
 *   in the quick menu stops and starts the receiver, so the client reconnects with a fresh stream);
 * - the update question over Home, until it is answered: only on Home with nothing else over it (a prompt wins,
 *   and the question comes back after it), never while a client streams. Back puts it off until the activity is
 *   made again, storing nothing; no automatic check runs before it is answered, and a Reset asks it again.
 *
 * An overlay is drawn above the layer under it and never rebuilds it: a page keeps what it remembers (a name
 * being typed, a list's position) and takes the focus back where it was once the overlay closes. A prompt for a
 * second client while one mirrors leaves the stream and its controls under it.
 *
 * A stream that starts brings Home back, so the picture is never hidden behind a settings page.
 */
@OptIn(ExperimentalComposeUiApi::class) // FocusRequester.saveFocusedChild / restoreFocusedChild
@Composable
fun ReceiverApp(
    deps: ReceiverAppDeps,
    navigator: Navigator = rememberNavigator(),
    video: @Composable () -> Unit = {},
) {
    val engine = deps.engine
    val state by engine.state.collectAsState()
    val stats by engine.stats.collectAsState()
    val stored by deps.settings.settings.collectAsState(initial = null)
    val updates = deps.updates
    val updateStatus = updates?.status?.collectAsState()?.value ?: UpdateStatus()
    // The update question was answered or put off with Back, in this activity. Once the answer is stored the mark
    // is dropped, so a Reset, which forgets the answer, brings the question back.
    var questionClosed by remember { mutableStateOf(false) }
    val answered = stored?.updateCheckAsked == true
    LaunchedEffect(answered) { if (answered) questionClosed = false }
    val tvName by deps.tvName.collectAsState()
    val app = deps.app.copy(tvName = tvName)
    val scope = rememberCoroutineScope()
    val controller = remember(deps) { SettingsController(deps.settings, engine, deps.toConfig) }
    val controlsActions = remember(deps) { StreamControlsActions(engine, deps.settings, scope, deps.toConfig) }
    // Watches a connected session for its first frame: the "No picture yet" card comes when it does not.
    val noPicture = remember(deps) { NoPictureState(deps.clock) }
    noPicture.Poll()
    LaunchedEffect(noPicture, state) { noPicture.onState(state) }
    LaunchedEffect(noPicture, stats) { noPicture.onStats(stats) }

    // The last address the engine gave, for the Home drawn under an overlay.
    var address by remember { mutableStateOf<String?>(null) }
    when (val now = state) {
        is ReceiverState.Idle -> now.address?.let { address = it }
        is ReceiverState.PinBraked -> now.address?.let { address = it }
        else -> Unit
    }
    // The loss the user left with Back to home (or its countdown); the engine keeps it until the next client.
    var dismissedLoss by remember { mutableStateOf<ReceiverState?>(null) }
    // The state under the prompts (PIN, braked PIN, Ask): the last one that was not a prompt, so a question
    // for a second client leaves the running stream drawn under it. It is kept outside the composition, so a
    // composition made again under a prompt still knows the stream under it.
    val session = deps.session
    val streams = (engine as? StreamCounter)?.streams?.collectAsState()
    val screenUnder = (engine as? ScreenUnderPrompt)?.under?.collectAsState()
    // One writer for the screen under: with the engine's screen fed, the state only moves the session count, so a
    // state collected later than the screen never overwrites a newer screen (see StreamSession.observe).
    screenUnder?.let { session.observeUnder(it.value) }
    session.observe(state)
    streams?.let { session.observeStream(it.value) }
    val under = session.under ?: state
    val currentUnder by rememberUpdatedState(under)
    // The stream state that saw its video stop: the black layer covers it until the state moves on.
    var stoppedOn by remember { mutableStateOf<ReceiverState?>(null) }
    LaunchedEffect(engine) {
        engine.events.collect {
            if (it is EngineEvent.VideoStopped) stoppedOn = currentUnder
            noPicture.onEvent(it)
        }
    }
    // Both marks hold for one state only: an equal state later (the same client again) starts afresh.
    LaunchedEffect(under) {
        if (under != stoppedOn) stoppedOn = null
        if (under != dismissedLoss) dismissedLoss = null
    }
    // The layer under the overlays, as one focus group that remembers its focused child.
    val underFocus = remember { FocusRequester() }

    Box(Modifier.fillMaxSize().background(Color.Black)) {
        video()
        val settings = stored ?: return@Box
        val shown =
            if (under is ReceiverState.ConnectionLost &&
                under == dismissedLoss
            ) {
                ReceiverState.Idle(settings.nameOn(tvName), address)
            } else {
                under
            }
        val stream = Reducers.stream(state, settings, app, stats)
        val braked = StreamReducers.pinBraked(state, settings, tvName)
        val base = Reducers.stream(shown, settings, app, stats, update = updateStatus.available)
        val mirroring = base is StreamUiState.Mirroring
        // A picture plays on a surface: the mirrored screen.
        val picture = mirroring
        val prompted = stream is StreamUiState.Pin || stream is StreamUiState.Ask || braked != null
        // Over the stream, or over Home; never over a settings page the user opened.
        val noPictureCard = noPicture.card(state).takeIf { mirroring || navigator.current == Destination.Home }
        val streaming = picture || base is StreamUiState.Audio
        val question =
            updates != null &&
                !settings.updateCheckAsked &&
                !questionClosed &&
                navigator.current == Destination.Home &&
                !streaming &&
                !prompted &&
                noPictureCard == null
        val overlay = prompted || noPictureCard != null || question

        LaunchedEffect(streaming) { if (streaming) navigator.open(Destination.Home) }

        val callbacks =
            StreamCallbacks(
                onSettings = { navigator.open(Destination.Settings()) },
                // Cancel drops the pairing client (the engine counts it as a failed entry).
                onPinCancel = engine::disconnect,
                onDecide = engine::decide,
                onBackHome = { dismissedLoss = under },
            )

        if (!picture || stoppedOn == under) Box(Modifier.fillMaxSize().background(Color.Black).testTag(ReceiverAppTags.BLACK))

        // The layer under the overlays notes its focused child when an overlay opens (this effect runs before the
        // overlay takes the focus, as it is composed first) and gives the focus back to it when the overlay closes.
        var hadOverlay by remember { mutableStateOf(overlay) }
        LaunchedEffect(overlay) {
            if (!hadOverlay && overlay) underFocus.saveFocusedChild()
            if (hadOverlay && !overlay && !underFocus.restoreFocusedChild()) underFocus.requestFocus()
            hadOverlay = overlay
        }

        // Never keyed by the overlay: rebuilding this layer would throw away what its pages remember.
        Box(
            Modifier
                .fillMaxSize()
                .focusRequester(underFocus)
                .focusGroup(),
        ) {
            AircastTheme {
                when {
                    streaming -> {
                        // One controls state per stream session: a new stream starts unmuted, menu closed.
                        val sessionId = session.id
                        key(sessionId) {
                            // Mute lasts for the session only, but the native engine keeps its mute for the next
                            // session (and across a stop and start): each new session unmutes it once, so the
                            // engine never stays muted under a menu that offers "Mute". A composition made again
                            // during the same session keeps the user's mute, on the engine and in the menu.
                            LaunchedEffect(sessionId) { if (session.takeUnmute(sessionId)) controlsActions.setMuted(false) }
                            val controls = remember(deps.clock) { StreamControlsState(deps.clock).also { it.updateMuted(session.muted) } }
                            // Written into this session only: a late write after another session started is dropped.
                            LaunchedEffect(controls) { snapshotFlow { controls.muted }.collect { session.setMuted(sessionId, it) } }
                            StreamLayer(base, deps.clock, callbacks)
                            StreamControlsHost(
                                settings,
                                stats,
                                controlsActions,
                                controls,
                                receiver = under,
                            )
                        }
                    }

                    navigator.current == Destination.Home -> {
                        StreamLayer(base, deps.clock, callbacks)
                    }

                    else -> {
                        Pages(deps, app, navigator, controller, updateStatus)
                    }
                }
            }
        }

        AircastTheme {
            if (stream is StreamUiState.Pin || stream is StreamUiState.Ask) StreamLayer(stream, deps.clock, callbacks)
            if (braked != null) PinBrakedOverlay(braked, onClose = engine::disconnect)
            if (noPictureCard != null && !prompted) {
                NoPictureCard(
                    noPictureCard,
                    onRestart = {
                        noPicture.dismiss()
                        controlsActions.restart()
                    },
                    onDismiss = noPicture::dismiss,
                )
            }
            if (question && updates != null) {
                UpdateQuestion(
                    onAnswer = {
                        questionClosed = true
                        updates.answer(it)
                    },
                    onLater = { questionClosed = true },
                )
            }
        }
    }
}

/** Whether [state] is a prompt drawn over the screen (PIN, braked PIN, Ask) rather than a screen of its own. */
internal fun isPrompt(state: ReceiverState): Boolean =
    state is ReceiverState.PinShown || state is ReceiverState.PinBraked || state is ReceiverState.AskPending

/** The settings and info destinations, on the charter's ground. */
@Composable
private fun Pages(
    deps: ReceiverAppDeps,
    app: AppInfo,
    navigator: Navigator,
    controller: SettingsController,
    updateStatus: UpdateStatus,
) {
    val back = { navigator.back() }
    Box(Modifier.fillMaxSize().background(AircastColors.Ground).testTag(ReceiverAppTags.PAGES)) {
        when (val destination = navigator.current) {
            Destination.Diagnostics -> {
                val diagnostics = remember { Reducers.diagnostics(deps.engine.diagnostics(), app, deps.platform()) }
                DiagnosticsScreen(diagnostics, onBack = { back() })
            }

            Destination.Source -> {
                SourceScreen(onBack = { back() })
            }

            Destination.Licence -> {
                LicenceRoute(onBack = { back() })
            }

            Destination.Credits -> {
                CreditsScreen(onBack = { back() })
            }

            Destination.Release -> {
                // A check that found no newer version since clears it: nothing is left to show, so back to About.
                val version = updateStatus.available
                if (version == null) LaunchedEffect(Unit) { back() } else ReleaseScreen(version, onBack = { back() })
            }

            else -> {
                if (isSettingsDestination(destination)) {
                    SettingsArea(navigator, controller, app, app.tvName, deps.clock, updates = deps.updates)
                }
            }
        }
    }
}
