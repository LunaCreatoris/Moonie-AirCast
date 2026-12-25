package fr.lunacreatoris.moonie.aircast.core

import kotlinx.coroutines.flow.first
import kotlinx.coroutines.test.runTest
import kotlin.test.Test
import kotlin.test.assertEquals

class InMemorySettingsRepositoryTest {
    @Test
    fun `starts from the defaults`() = runTest {
        assertEquals(ReceiverSettings(), InMemorySettingsRepository().settings.first())
    }

    @Test
    fun `update applies the transform to the current settings`() = runTest {
        val repository = InMemorySettingsRepository()
        repository.update { it.copy(customName = "Living room") }
        repository.update { it.copy(hevc = !it.hevc, avOffsetMs = it.avOffsetMs + 20) }
        val settings = repository.settings.first()
        assertEquals("Living room", settings.customName)
        assertEquals(false, settings.hevc)
        assertEquals(20, settings.avOffsetMs)
    }

    @Test
    fun `reset puts every setting back to its default`() = runTest {
        val repository = InMemorySettingsRepository(ReceiverSettings(customName = "Bedroom", nerd = true, screenBorderPermille = 35))
        repository.reset()
        assertEquals(ReceiverSettings(), repository.settings.first())
    }
}
