package fr.lunacreatoris.moonie.aircast.core

import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update

/** Where the settings live. The app stores them on disk (settings/); tests and goldens keep them in memory. */
interface SettingsRepository {
    /** The current settings, then every change. */
    val settings: Flow<ReceiverSettings>

    /** Replaces the settings with [transform] applied to the current ones, atomically. */
    suspend fun update(transform: (ReceiverSettings) -> ReceiverSettings)

    /** Puts every setting back to its default. */
    suspend fun reset()
}

/** A [SettingsRepository] kept in memory, starting from [initial]. */
class InMemorySettingsRepository(initial: ReceiverSettings = ReceiverSettings()) : SettingsRepository {
    private val state = MutableStateFlow(initial)

    override val settings: StateFlow<ReceiverSettings> = state.asStateFlow()

    override suspend fun update(transform: (ReceiverSettings) -> ReceiverSettings) {
        state.update(transform)
    }

    override suspend fun reset() {
        state.value = ReceiverSettings()
    }
}
