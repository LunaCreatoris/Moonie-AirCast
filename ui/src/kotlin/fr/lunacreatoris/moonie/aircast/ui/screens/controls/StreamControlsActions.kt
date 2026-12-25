package fr.lunacreatoris.moonie.aircast.ui.screens.controls

import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverEngine
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.SettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ui.SettingId
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsActions
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch

/**
 * What the quick menu's controls do, on the engine contract and the settings store:
 * - Disconnect ends the stream;
 * - Restart ends the session and starts the receiver again (see [restart]);
 * - Mute goes to the engine only: it lasts for the session and is never persisted;
 * - A/V sync applies live on the engine and is stored as the A/V sync setting;
 * - Nerd mode is the stored setting.
 */
class StreamControlsActions(
    private val engine: ReceiverEngine,
    private val settings: SettingsRepository,
    private val scope: CoroutineScope,
    /** Resolves the stored settings for this device, as the engine runs them (the app's ReceiverAppDeps.toConfig). */
    private val toConfig: (ReceiverSettings) -> ReceiverConfig,
) {
    fun disconnect() = engine.disconnect()

    /**
     * Ends the session and restarts the receiver: the engine stops (every client is dropped, the screen cleared,
     * the mDNS records withdrawn), then starts again on the stored settings and publishes itself anew. A client
     * whose first keyframe was lost then reconnects and sends a fresh stream, keyframe first: AirPlay sends one
     * per stream and the receiver cannot ask for another. Nothing is written: the settings, the access mode and
     * the paired devices stay as they are.
     */
    fun restart(): Job = scope.launch {
        val current = settings.settings.first()
        engine.stop()
        engine.start(toConfig(current))
    }

    /** Mutes or unmutes this session's sound. Never written to [settings]. */
    fun setMuted(muted: Boolean) = engine.setMuted(muted)

    /**
     * Moves the A/V offset one step later for the sound ([up]) or for the picture, clamped to the setting's
     * range. The step is taken from the stored value inside the store's atomic update, so quick presses never
     * lose a step, and the engine gets every new value at once.
     */
    fun stepAvOffset(up: Boolean): Job = scope.launch {
        settings.update { current ->
            val next = SettingsActions.nextAvOffset(current.avOffsetMs, up)
            engine.setAvOffsetMs(next)
            current.copy(avOffsetMs = next)
        }
    }

    /** Flips the stored nerd mode setting. */
    fun toggleNerd(): Job = scope.launch { settings.update { SettingsActions.toggle(it, SettingId.Nerd) } }
}
