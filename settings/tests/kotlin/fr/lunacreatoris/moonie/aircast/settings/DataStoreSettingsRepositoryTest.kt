package fr.lunacreatoris.moonie.aircast.settings

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import java.io.File
import java.nio.file.Files
import kotlin.test.AfterTest
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class DataStoreSettingsRepositoryTest {
    private val dir: File = Files.createTempDirectory("aircast-settings").toFile()
    private val file = File(dir, DataStoreSettingsRepository.FILE_NAME)

    @AfterTest
    fun cleanUp() {
        dir.deleteRecursively()
    }

    /** Runs [block] with a repository on [file] whose scope is cancelled afterwards, freeing the file. */
    private fun <T> withRepository(block: suspend (DataStoreSettingsRepository) -> T): T = runBlocking {
        val job = SupervisorJob()
        val scope = CoroutineScope(Dispatchers.IO + job)
        try {
            block(DataStoreSettingsRepository.create(file, scope))
        } finally {
            job.cancelAndJoin()
        }
    }

    @Test
    fun `a missing file gives the defaults and is not created by reading`() {
        assertEquals(ReceiverSettings(), withRepository { it.settings.first() })
    }

    @Test
    fun `an empty file gives the defaults`() {
        file.writeBytes(ByteArray(0))
        assertEquals(ReceiverSettings(), withRepository { it.settings.first() })
    }

    @Test
    fun `updates persist across repositories`() {
        withRepository { repo ->
            repo.update { it.copy(customName = "Attic", access = AccessMode.OPEN) }
            repo.update { it.copy(nerd = true) }
        }
        assertEquals(ReceiverSettings(customName = "Attic", access = AccessMode.OPEN, nerd = true), withRepository { it.settings.first() })
        assertTrue(file.readText().contains("customName=Attic\n"))
    }

    @Test
    fun `reset puts every setting back to its default, on disk too`() {
        withRepository { repo ->
            repo.update { it.copy(customName = "Attic", hevc = false, screenBorderPermille = 35) }
            repo.reset()
            assertEquals(ReceiverSettings(), repo.settings.first())
        }
        assertEquals(ReceiverSettingsSerializer.encode(ReceiverSettings()).toString(Charsets.UTF_8), file.readText())
    }

    @Test
    fun `a corrupt file is replaced with the defaults`() {
        file.writeText("not settings\n")
        assertEquals(ReceiverSettings(), withRepository { it.settings.first() })
        withRepository { it.update { s -> s.copy(nerd = true) } }
        assertEquals(ReceiverSettings(nerd = true), withRepository { it.settings.first() })
    }

    @Test
    fun `concurrent updates are applied one after the other`() {
        val result = withRepository { repo ->
            coroutineScope {
                (1..20).map { async { repo.update { s -> s.copy(avOffsetMs = s.avOffsetMs + 10) } } }.awaitAll()
            }
            repo.settings.first()
        }
        assertEquals(200, result.avOffsetMs)
    }
}
