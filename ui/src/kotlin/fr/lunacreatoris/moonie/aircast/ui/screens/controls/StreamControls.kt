package fr.lunacreatoris.moonie.aircast.ui.screens.controls

import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEvent
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.unit.Dp
import fr.lunacreatoris.moonie.aircast.core.Clock
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.StreamStats
import fr.lunacreatoris.moonie.aircast.core.ui.NerdStripUiState
import fr.lunacreatoris.moonie.aircast.core.ui.QuickMenuUiState
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import fr.lunacreatoris.moonie.aircast.ui.components.EditOverlayHost
import fr.lunacreatoris.moonie.aircast.ui.components.EditState
import fr.lunacreatoris.moonie.aircast.ui.components.rememberEditOverlayState
import fr.lunacreatoris.moonie.aircast.ui.components.rememberEditState
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import kotlinx.coroutines.delay

/*
 * The in-stream controls: the layer drawn over the mirrored picture or the audio screen. It holds the nerd strip (top left, when
 * nerd mode is on) and the quick menu (bottom centre, opened by OK on the remote). The picture itself is drawn
 * underneath by the stream screen, so this layer is transparent everywhere else.
 */

/** Test tag of the layer, which takes the remote's keys while the menu is closed. */
const val STREAM_CONTROLS_TAG: String = "controls-layer"

/** The TV's safe margins (some sets crop the picture's edges): 44 px at the top and bottom, 64 px at the sides. */
internal val SAFE_TOP: Dp = 44.mpx
internal val SAFE_SIDE: Dp = 64.mpx

/** How often the open menu checks whether its idle delay ran out, in ms. */
const val IDLE_POLL_MS: Long = 100L

/** The keys that open the menu: the remote's OK and a keyboard's Enter. */
private val OK_KEYS = setOf(Key.DirectionCenter, Key.Enter, Key.NumPadEnter)

/** The keys that close the menu: the remote's Back and a keyboard's Escape. */
private val BACK_KEYS = setOf(Key.Back, Key.Escape)

/**
 * The stateless layer. [menuOpen] shows the quick menu with the focus on [initialFocus]. Closed, OK calls
 * [onOpenMenu]; open, every key calls [onMenuKey] (the idle countdown starts again) and Back calls
 * [onCloseMenu]. Up and down are swallowed while the menu is open, so the focus never leaves the bar.
 * While the A/V control is in edit mode, the rest of the layer dims and Back leaves edit mode first; the next
 * Back closes the menu. [initialAvEditing] opens the menu with the A/V control in edit mode (goldens).
 */
@Composable
fun StreamControls(
    nerd: NerdStripUiState?,
    fpsHistory: FpsHistory,
    menu: QuickMenuUiState,
    menuOpen: Boolean,
    onOpenMenu: () -> Unit,
    onCloseMenu: () -> Unit,
    onMenuKey: () -> Unit,
    onDisconnect: () -> Unit,
    onRestart: () -> Unit,
    onToggleNerd: () -> Unit,
    onToggleMute: () -> Unit,
    onStepAvOffset: (up: Boolean) -> Unit,
    modifier: Modifier = Modifier,
    initialFocus: QuickMenuItem = QuickMenuItem.Disconnect,
    initialAvEditing: Boolean = false,
) {
    val layerFocus = remember { FocusRequester() }
    val menuFocus = remember { QuickMenuFocus() }
    val overlay = rememberEditOverlayState()
    val avEdit = rememberEditState(AV_SYNC_CORNER, initialAvEditing, overlay)
    EditOverlayHost(
        modifier
            .fillMaxSize()
            .testTag(STREAM_CONTROLS_TAG)
            .onPreviewKeyEvent { event -> handleKey(event, menuOpen, avEdit, onOpenMenu, onCloseMenu, onMenuKey) }
            .focusRequester(layerFocus)
            .focusable(enabled = !menuOpen),
        state = overlay,
    ) {
        if (nerd != null) {
            NerdStrip(nerd, fpsHistory, Modifier.align(Alignment.TopStart).padding(top = SAFE_TOP, start = SAFE_SIDE))
        }
        if (menuOpen) {
            QuickMenu(
                state = menu,
                focus = menuFocus,
                onDisconnect = onDisconnect,
                onRestart = onRestart,
                onToggleNerd = onToggleNerd,
                onToggleMute = onToggleMute,
                onStepAvOffset = onStepAvOffset,
                modifier = Modifier.align(Alignment.BottomCenter).padding(bottom = SAFE_TOP),
                avEdit = avEdit,
            )
        }
    }
    LaunchedEffect(menuOpen) {
        if (!menuOpen) avEdit.stop()
        if (menuOpen) menuFocus.requester(initialFocus).requestFocus() else layerFocus.requestFocus()
    }
}

private fun handleKey(
    event: KeyEvent,
    menuOpen: Boolean,
    avEdit: EditState,
    onOpenMenu: () -> Unit,
    onCloseMenu: () -> Unit,
    onMenuKey: () -> Unit,
): Boolean {
    val down = event.type == KeyEventType.KeyDown
    val up = event.type == KeyEventType.KeyUp
    if (!menuOpen) {
        if (event.key !in OK_KEYS) return false
        // Open on the key's release, so the same press never also clicks the item that takes the focus.
        if (up) onOpenMenu()
        return down || up
    }
    if (down) onMenuKey()
    return when (event.key) {
        in BACK_KEYS -> {
            // A first Back leaves the A/V control's edit mode; only the next one closes the menu.
            if (up) {
                if (avEdit.editing) avEdit.stop() else onCloseMenu()
            }
            true
        }
        Key.DirectionUp, Key.DirectionDown -> true
        else -> false
    }
}

/** Remembers the controls' state for one stream, on [clock]. */
@Composable
fun rememberStreamControlsState(clock: Clock): StreamControlsState = remember(clock) { StreamControlsState(clock) }

/**
 * The layer wired to the engine and the settings: the stream screen shows it over the picture while a stream
 * plays. Nerd mode and the A/V offset come from [settings]; the mute and the open menu from [state]; the strip's
 * figures from [stats], shaped by the stream in [receiver] (mirroring or audio only; mirroring's
 * strip when null). The menu closes after [StreamControlsState.idleCloseMs] without a key, timed on the
 * state's clock.
 */
@Composable
fun StreamControlsHost(
    settings: ReceiverSettings,
    stats: StreamStats?,
    actions: StreamControlsActions,
    state: StreamControlsState,
    modifier: Modifier = Modifier,
    receiver: ReceiverState? = null,
) {
    val video = stats?.video
    LaunchedEffect(video) { if (video != null) state.recordFps(video.framesPerSecond) }
    LaunchedEffect(state.menuOpen) {
        while (state.menuOpen) {
            delay(IDLE_POLL_MS)
            state.closeIfIdle()
        }
    }
    StreamControls(
        nerd = if (receiver == null) Reducers.nerdStrip(settings, stats) else Reducers.nerdStrip(settings, stats, receiver),
        fpsHistory = state.fpsHistory,
        menu = Reducers.quickMenu(settings, state.muted),
        menuOpen = state.menuOpen,
        onOpenMenu = state::open,
        onCloseMenu = state::close,
        onMenuKey = state::onKey,
        onDisconnect = {
            state.close()
            actions.disconnect()
        },
        onRestart = {
            state.close()
            actions.restart()
        },
        onToggleNerd = { actions.toggleNerd() },
        onToggleMute = {
            val muted = !state.muted
            state.updateMuted(muted)
            actions.setMuted(muted)
        },
        onStepAvOffset = { up -> actions.stepAvOffset(up) },
        modifier = modifier,
    )
}
