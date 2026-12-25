package fr.lunacreatoris.moonie.aircast.ui.screens.settings

import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.PairedDevice
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverEngine
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.SettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import fr.lunacreatoris.moonie.aircast.core.ui.SettingId
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsActions
import kotlinx.coroutines.flow.Flow

/**
 * What the settings screens do: every change is stored through [repository], then the stored settings reach
 * [engine] with [ReceiverEngine.apply]; paired devices are removed and blocked on the engine. [toConfig] resolves
 * settings for this device (the TV's name unless renamed, its id, the display's size for Match screen); the app
 * gives it.
 */
class SettingsController(
    private val repository: SettingsRepository,
    private val engine: ReceiverEngine,
    private val toConfig: (ReceiverSettings) -> ReceiverConfig,
) {
    /** The stored settings, then every change. */
    val settings: Flow<ReceiverSettings> get() = repository.settings

    /** The engine, for its state (the network address) and diagnostics. */
    val receiver: ReceiverEngine get() = engine

    /** Stores [transform] applied to the current settings, then applies the result. Returns what was stored. */
    suspend fun update(transform: (ReceiverSettings) -> ReceiverSettings): ReceiverSettings {
        var stored: ReceiverSettings? = null
        repository.update { current -> transform(current).also { stored = it } }
        val result = checkNotNull(stored) { "the repository did not run the update" }
        engine.apply(toConfig(result))
        return result
    }

    suspend fun toggle(id: SettingId): ReceiverSettings = update { SettingsActions.toggle(it, id) }

    suspend fun cycle(id: SettingId, forward: Boolean): ReceiverSettings = update { SettingsActions.cycle(it, id, forward) }

    suspend fun stepAvOffset(up: Boolean): ReceiverSettings = update { SettingsActions.stepAvOffset(it, up) }

    /** Moves the stepper row [id] (A/V sync, screen border) one step up ([up]) or down. */
    suspend fun step(id: SettingId, up: Boolean): ReceiverSettings = update { SettingsActions.step(it, id, up) }

    /** Renames the receiver; false, with nothing stored or applied, when [name] cannot be a name. */
    suspend fun rename(name: String): Boolean {
        if (Reducers.validateName(name) != null) return false
        update { SettingsActions.rename(it, name) }
        return true
    }

    /** Drops the custom name: the receiver goes by the TV's own name again, and follows it when the TV is renamed. */
    suspend fun useTvName(): ReceiverSettings = update(SettingsActions::useTvName)

    suspend fun pairedDevices(): List<PairedDevice> = engine.pairedDevices()

    fun removeDevice(id: DeviceId) = engine.removeDevice(id)

    fun setBlocked(id: DeviceId, blocked: Boolean) = engine.setBlocked(id, blocked)

    /** Forgets every paired and blocked device, puts every setting back to its default and applies them. */
    suspend fun reset() {
        for (device in engine.pairedDevices()) engine.removeDevice(device.id)
        repository.reset()
        update { it }
    }
}
