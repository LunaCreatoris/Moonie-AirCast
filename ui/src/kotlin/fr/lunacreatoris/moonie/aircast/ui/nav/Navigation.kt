package fr.lunacreatoris.moonie.aircast.ui.nav

import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection

/**
 * The screens the user moves between with the remote. Stream screens (PIN, Ask, mirroring, audio, connection
 * lost) are not destinations: they follow the engine's state and show over whatever destination is open.
 */
sealed interface Destination {
    data object Home : Destination

    data class Settings(val section: SettingsSection = SettingsSection.Receiver) : Destination

    data object Rename : Destination

    data object PairedDevices : Destination

    data object ResetConfirm : Destination

    data object Diagnostics : Destination

    data object Source : Destination

    data object Licence : Destination

    data object Credits : Destination

    /** Where to get the newer version the update check found. */
    data object Release : Destination
}

/** An immutable back stack: never empty, Home at the bottom. Every operation returns a new stack. */
data class BackStack(val entries: List<Destination> = listOf(Destination.Home)) {
    init {
        require(entries.isNotEmpty() && entries.first() == Destination.Home) { "a back stack starts at Home" }
    }

    val current: Destination get() = entries.last()

    /** Whether Back stays in the app (false on Home: Back leaves it). */
    val canGoBack: Boolean get() = entries.size > 1

    /** Opens [destination] on top; opening the current one again changes nothing. Home clears the stack. */
    fun push(destination: Destination): BackStack = when (destination) {
        Destination.Home -> BackStack()
        current -> this
        else -> BackStack(entries + destination)
    }

    /** Replaces the current destination (switching settings sections), Home staying at the bottom. */
    fun replace(destination: Destination): BackStack =
        if (!canGoBack || destination == Destination.Home) push(destination) else BackStack(entries.dropLast(1) + destination)

    /** Goes back one screen; on Home, stays there. */
    fun pop(): BackStack = if (canGoBack) BackStack(entries.dropLast(1)) else this
}

/** The back stack as Compose state: screens call these and recompose on change. */
class Navigator(initial: BackStack = BackStack()) {
    var stack: BackStack by mutableStateOf(initial)
        private set

    val current: Destination get() = stack.current

    fun open(destination: Destination) {
        stack = stack.push(destination)
    }

    fun replace(destination: Destination) {
        stack = stack.replace(destination)
    }

    /** Goes back; false when already on Home (the caller then lets the system handle Back). */
    fun back(): Boolean {
        if (!stack.canGoBack) return false
        stack = stack.pop()
        return true
    }
}

@Composable
fun rememberNavigator(initial: BackStack = BackStack()): Navigator = remember { Navigator(initial) }
