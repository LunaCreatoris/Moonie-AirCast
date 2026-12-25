package fr.lunacreatoris.moonie.aircast.core.update

import fr.lunacreatoris.moonie.aircast.core.InMemorySettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.SettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ui.UpdateResult
import fr.lunacreatoris.moonie.aircast.core.ui.UpdateStatus
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.test.StandardTestDispatcher
import kotlinx.coroutines.test.TestScope
import kotlinx.coroutines.test.advanceUntilIdle
import kotlinx.coroutines.test.runTest
import kotlin.coroutines.CoroutineContext
import kotlin.coroutines.EmptyCoroutineContext
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

class UpdateControllerTest {
    private val asked = ReceiverSettings(updateCheckAsked = true, updateCheck = true)

    /** A fake GitHub: answers [tag] (or [answer] when set), counts the requests, can hold them with [gate]. */
    private class FakeServer {
        var tag: String = "v0.2.0"
        var answer: UpdateTransport? = null
        var gate: CompletableDeferred<Unit>? = null
        var requests = 0
        var onFetch: () -> Unit = {}

        suspend fun fetch(): UpdateTransport {
            requests++
            onFetch()
            gate?.await()
            return answer ?: UpdateTransport.Response(200, tag.toByteArray(Charsets.UTF_8))
        }
    }

    private val read: (ByteArray) -> ReleaseFields? = { ReleaseFields(it.toString(Charsets.UTF_8)) }

    /** Runs its blocks on [inner] and tells whether one of them is running now. */
    private class SpyDispatcher(private val inner: CoroutineDispatcher) : CoroutineDispatcher() {
        var inside = false

        override fun dispatch(context: CoroutineContext, block: Runnable) =
            inner.dispatch(context) {
                inside = true
                try {
                    block.run()
                } finally {
                    inside = false
                }
            }
    }

    private class Rig(
        val scope: TestScope,
        initial: ReceiverSettings,
        val repository: SettingsRepository = InMemorySettingsRepository(initial),
    ) {
        val clock = ManualClock()
        val server = FakeServer()
        val logs = mutableListOf<String>()
        val settings get() = (repository as InMemorySettingsRepository).settings.value
    }

    private fun TestScope.rig(
        initial: ReceiverSettings = ReceiverSettings(),
        repository: SettingsRepository? = null,
        reader: (ByteArray) -> ReleaseFields? = read,
        parsing: CoroutineContext = EmptyCoroutineContext,
    ): Pair<Rig, UpdateController> {
        val rig = if (repository == null) Rig(this, initial) else Rig(this, initial, repository)
        val controller = UpdateController(rig.repository, rig.clock, "0.1.0", this, rig.server::fetch, reader, parsing, rig.logs::add)
        return rig to controller
    }

    @Test
    fun `nothing is checked before the question is answered`() = runTest {
        val (rig, updates) = rig()
        updates.launch()
        updates.tick()
        rig.clock.advanceMs(UpdateCheck.INTERVAL_MS * 3)
        updates.tick()
        advanceUntilIdle()
        assertEquals(0, rig.server.requests)
        assertNull(rig.settings.updateLastCheckEpochMs)
        assertEquals(UpdateStatus(), updates.status.value)
        assertTrue(rig.logs.isEmpty())
    }

    @Test
    fun `answering yes stores the answer and checks at once`() = runTest {
        val (rig, updates) = rig()
        updates.answer(true)
        advanceUntilIdle()
        assertTrue(rig.settings.updateCheckAsked)
        assertTrue(rig.settings.updateCheck)
        assertEquals(1, rig.server.requests)
        assertEquals(rig.clock.nowEpochMs(), rig.settings.updateLastCheckEpochMs)
        // Automatic: the version is known, no result is shown in place.
        assertEquals(UpdateStatus(available = "0.2.0"), updates.status.value)
        assertEquals(listOf("update check: version 0.2.0 is available"), rig.logs)
    }

    @Test
    fun `answering no stores the answer and never checks`() = runTest {
        val (rig, updates) = rig()
        updates.answer(false)
        advanceUntilIdle()
        updates.launch()
        rig.clock.advanceMs(UpdateCheck.INTERVAL_MS * 2)
        updates.tick()
        advanceUntilIdle()
        assertTrue(rig.settings.updateCheckAsked)
        assertFalse(rig.settings.updateCheck)
        assertEquals(0, rig.server.requests)
    }

    @Test
    fun `the switch counts as the answer`() = runTest {
        val (rig, updates) = rig()
        updates.setEnabled(false)
        advanceUntilIdle()
        assertEquals(ReceiverSettings(updateCheckAsked = true, updateCheck = false), rig.settings)
        assertEquals(0, rig.server.requests)
        updates.setEnabled(true)
        advanceUntilIdle()
        assertTrue(rig.settings.updateCheckAsked && rig.settings.updateCheck)
        assertEquals(1, rig.server.requests)
        // Turned off and on again within the day: no second request.
        updates.setEnabled(false)
        updates.setEnabled(true)
        advanceUntilIdle()
        assertEquals(1, rig.server.requests)
    }

    @Test
    fun `launch checks once per instance`() = runTest {
        val (rig, updates) = rig(asked.copy(updateLastCheckEpochMs = ManualClock.DEFAULT_START_EPOCH_MS))
        updates.launch()
        advanceUntilIdle()
        updates.launch()
        advanceUntilIdle()
        assertEquals(1, rig.server.requests)
    }

    @Test
    fun `the timer waits a day between checks`() = runTest {
        val (rig, updates) = rig(asked)
        updates.tick()
        advanceUntilIdle()
        assertEquals(1, rig.server.requests)
        rig.clock.advanceMs(UpdateCheck.INTERVAL_MS - 1)
        updates.tick()
        advanceUntilIdle()
        assertEquals(1, rig.server.requests)
        rig.clock.advanceMs(1)
        updates.tick()
        advanceUntilIdle()
        assertEquals(2, rig.server.requests)
    }

    @Test
    fun `check now runs with the check off and shows its result in place`() = runTest {
        val (rig, updates) = rig()
        rig.server.gate = CompletableDeferred()
        updates.checkNow()
        assertEquals(UpdateStatus(checking = true), updates.status.value)
        advanceUntilIdle()
        assertEquals(1, rig.server.requests)
        rig.server.gate!!.complete(Unit)
        advanceUntilIdle()
        assertEquals(UpdateStatus(result = UpdateResult.Newer, available = "0.2.0"), updates.status.value)
        // Check now is no answer to the question.
        assertFalse(rig.settings.updateCheckAsked)
        assertFalse(rig.settings.updateCheck)
    }

    @Test
    fun `check now clears the last result at once`() = runTest {
        val (rig, updates) = rig()
        rig.server.tag = "v0.1.0"
        updates.checkNow()
        advanceUntilIdle()
        assertEquals(UpdateStatus(result = UpdateResult.Latest), updates.status.value)
        rig.server.gate = CompletableDeferred()
        updates.checkNow()
        assertEquals(UpdateStatus(checking = true), updates.status.value)
        rig.server.gate!!.complete(Unit)
        advanceUntilIdle()
    }

    @Test
    fun `presses while a check runs send no second request`() = runTest {
        val (rig, updates) = rig(asked)
        rig.server.gate = CompletableDeferred()
        updates.checkNow()
        advanceUntilIdle()
        repeat(5) { updates.checkNow() }
        updates.tick()
        updates.launch()
        advanceUntilIdle()
        assertEquals(1, rig.server.requests)
        rig.server.gate!!.complete(Unit)
        advanceUntilIdle()
        assertEquals(1, rig.server.requests)
        assertEquals(UpdateResult.Newer, updates.status.value.result)
    }

    @Test
    fun `a check now during an automatic check shows that check's result in place`() = runTest {
        val (rig, updates) = rig(asked)
        rig.server.gate = CompletableDeferred()
        updates.launch()
        advanceUntilIdle()
        assertEquals(1, rig.server.requests)
        updates.checkNow()
        assertEquals(UpdateStatus(checking = true), updates.status.value)
        rig.server.gate!!.complete(Unit)
        advanceUntilIdle()
        assertEquals(1, rig.server.requests)
        assertEquals(UpdateStatus(result = UpdateResult.Newer, available = "0.2.0"), updates.status.value)
    }

    @Test
    fun `a check now made while an automatic check finds nothing due still checks`() = runTest {
        val (rig, updates) = rig(asked.copy(updateLastCheckEpochMs = ManualClock.DEFAULT_START_EPOCH_MS))
        updates.tick() // not due: the last check is now
        updates.checkNow()
        advanceUntilIdle()
        assertEquals(1, rig.server.requests)
        assertEquals(UpdateResult.Newer, updates.status.value.result)
        assertFalse(updates.status.value.checking)
    }

    @Test
    fun `the time of the check is stored before the request goes out`() = runTest {
        val (rig, updates) = rig(asked)
        var stampedFirst: Long? = null
        rig.server.onFetch = { stampedFirst = rig.settings.updateLastCheckEpochMs }
        updates.launch()
        advanceUntilIdle()
        assertEquals(rig.clock.nowEpochMs(), stampedFirst)
    }

    @Test
    fun `a settings write that fails sends nothing`() = runTest {
        val broken = object : SettingsRepository {
            val inner = InMemorySettingsRepository(asked)
            override val settings: Flow<ReceiverSettings> = inner.settings
            override suspend fun update(transform: (ReceiverSettings) -> ReceiverSettings) = throw java.io.IOException("disk full")
            override suspend fun reset() = inner.reset()
        }
        val (rig, updates) = rig(repository = broken)
        updates.launch()
        advanceUntilIdle()
        assertEquals(0, rig.server.requests)
        assertEquals(listOf("update check failed: settings not written"), rig.logs)
        updates.checkNow()
        advanceUntilIdle()
        assertEquals(0, rig.server.requests)
        assertEquals(UpdateStatus(result = UpdateResult.Failed), updates.status.value)
        updates.answer(true)
        updates.setEnabled(true)
        advanceUntilIdle()
        assertEquals(0, rig.server.requests)
        assertEquals(4, rig.logs.count { it == "update check failed: settings not written" })
    }

    @Test
    fun `a settings read that fails ends the check as failed, without a crash`() = runTest {
        val unreadable = object : SettingsRepository {
            override val settings: Flow<ReceiverSettings> = flow { throw java.io.IOException("disk error") }
            override suspend fun update(transform: (ReceiverSettings) -> ReceiverSettings) = Unit
            override suspend fun reset() = Unit
        }
        val (rig, updates) = rig(repository = unreadable)
        updates.launch()
        advanceUntilIdle()
        assertEquals(0, rig.server.requests)
        assertEquals(UpdateStatus(), updates.status.value)
        assertEquals(listOf("update check failed: settings not read"), rig.logs)
        updates.checkNow()
        assertTrue(updates.status.value.checking)
        advanceUntilIdle()
        assertEquals(0, rig.server.requests)
        assertEquals(UpdateStatus(result = UpdateResult.Failed), updates.status.value)
        assertEquals(2, rig.logs.size)
    }

    @Test
    fun `the answer is read in the parsing context`() = runTest {
        val parsing = SpyDispatcher(StandardTestDispatcher(testScheduler))
        var readInside: Boolean? = null
        val (rig, updates) = rig(
            asked,
            reader = {
                readInside = parsing.inside
                read(it)
            },
            parsing = parsing,
        )
        updates.checkNow()
        advanceUntilIdle()
        assertEquals(true, readInside)
        assertFalse(parsing.inside)
        assertEquals(UpdateStatus(result = UpdateResult.Newer, available = "0.2.0"), updates.status.value)
        assertEquals(1, rig.server.requests)
    }

    @Test
    fun `an automatic failure is silent, a check now shows it`() = runTest {
        val (rig, updates) = rig(asked)
        rig.server.answer = UpdateTransport.Response(503, ByteArray(0))
        updates.launch()
        advanceUntilIdle()
        assertEquals(UpdateStatus(), updates.status.value)
        assertEquals(listOf("update check failed: HTTP 503"), rig.logs)
        updates.checkNow()
        advanceUntilIdle()
        assertEquals(UpdateStatus(result = UpdateResult.Failed), updates.status.value)
    }

    @Test
    fun `a failure keeps the version found before, the latest clears it`() = runTest {
        val (rig, updates) = rig(asked)
        updates.checkNow()
        advanceUntilIdle()
        assertEquals("0.2.0", updates.status.value.available)
        rig.server.answer = UpdateTransport.Failure("timeout")
        updates.checkNow()
        advanceUntilIdle()
        assertEquals(UpdateStatus(result = UpdateResult.Failed, available = "0.2.0"), updates.status.value)
        rig.server.answer = null
        rig.server.tag = "v0.1.0"
        updates.checkNow()
        advanceUntilIdle()
        assertEquals(UpdateStatus(result = UpdateResult.Latest), updates.status.value)
        assertEquals(
            listOf(
                "update check: version 0.2.0 is available",
                "update check failed: timeout",
                "update check: this is the latest version",
            ),
            rig.logs,
        )
    }

    @Test
    fun `a fetch or a reader that throws fails with a class name only`() = runTest {
        val clock = ManualClock()
        val logs = mutableListOf<String>()
        val repository = InMemorySettingsRepository(asked)
        val throwing = UpdateController(
            repository, clock, "0.1.0", this,
            { throw IllegalStateException("https://example.com/secret") }, read, EmptyCoroutineContext, logs::add,
        )
        throwing.checkNow()
        advanceUntilIdle()
        assertEquals(listOf("update check failed: IllegalStateException"), logs)
        assertEquals(UpdateResult.Failed, throwing.status.value.result)

        logs.clear()
        val badReader = UpdateController(
            repository, clock, "0.1.0", this,
            { UpdateTransport.Response(200, "x".toByteArray()) }, { error("boom") }, EmptyCoroutineContext, logs::add,
        )
        badReader.checkNow()
        advanceUntilIdle()
        assertEquals(listOf("update check failed: malformed answer"), logs)
    }

    @Test
    fun `opening About clears the result, except while checking`() = runTest {
        val (rig, updates) = rig()
        updates.checkNow()
        advanceUntilIdle()
        updates.pageOpened()
        assertEquals(UpdateStatus(available = "0.2.0"), updates.status.value)
        rig.server.gate = CompletableDeferred()
        updates.checkNow()
        updates.pageOpened()
        assertEquals(UpdateStatus(checking = true, available = "0.2.0"), updates.status.value)
        rig.server.gate!!.complete(Unit)
        advanceUntilIdle()
    }

    @Test
    fun `reset forgets the version found and the result shown`() = runTest {
        val (_, updates) = rig(asked)
        updates.checkNow()
        advanceUntilIdle()
        assertEquals(UpdateStatus(result = UpdateResult.Newer, available = "0.2.0"), updates.status.value)
        updates.reset()
        assertEquals(UpdateStatus(), updates.status.value)
    }

    @Test
    fun `a check whose request went out before a reset drops its outcome`() = runTest {
        val (rig, updates) = rig(asked)
        rig.server.gate = CompletableDeferred()
        updates.checkNow()
        advanceUntilIdle()
        assertEquals(1, rig.server.requests)
        updates.reset()
        assertEquals(UpdateStatus(), updates.status.value)
        rig.server.gate!!.complete(Unit)
        advanceUntilIdle()
        assertEquals(UpdateStatus(), updates.status.value)
        assertTrue(rig.logs.isEmpty())
        // The next check runs as usual.
        rig.server.gate = null
        updates.checkNow()
        advanceUntilIdle()
        assertEquals(2, rig.server.requests)
        assertEquals(UpdateStatus(result = UpdateResult.Newer, available = "0.2.0"), updates.status.value)
    }

    @Test
    fun `a check that has not sent its request when a reset comes never sends it`() = runTest {
        val writing = CompletableDeferred<Unit>()
        val slow = object : SettingsRepository {
            val inner = InMemorySettingsRepository(asked)
            override val settings: Flow<ReceiverSettings> = inner.settings

            override suspend fun update(transform: (ReceiverSettings) -> ReceiverSettings) {
                writing.await()
                inner.update(transform)
            }

            override suspend fun reset() = inner.reset()
        }
        val (rig, updates) = rig(repository = slow)
        updates.checkNow()
        advanceUntilIdle()
        updates.reset()
        writing.complete(Unit)
        advanceUntilIdle()
        assertEquals(0, rig.server.requests)
        assertEquals(UpdateStatus(), updates.status.value)
        assertTrue(rig.logs.isEmpty())
    }

    @Test
    fun `a check reading the settings when a reset comes never sends`() = runTest {
        val reading = CompletableDeferred<Unit>()
        val slow = object : SettingsRepository {
            val inner = InMemorySettingsRepository(asked)
            override val settings: Flow<ReceiverSettings> = flow {
                reading.await()
                emit(inner.settings.value)
            }

            override suspend fun update(transform: (ReceiverSettings) -> ReceiverSettings) = inner.update(transform)

            override suspend fun reset() = inner.reset()
        }
        val (rig, updates) = rig(repository = slow)
        updates.launch()
        advanceUntilIdle()
        updates.reset()
        reading.complete(Unit)
        advanceUntilIdle()
        assertEquals(0, rig.server.requests)
        assertNull(slow.inner.settings.value.updateLastCheckEpochMs)
        assertEquals(UpdateStatus(), updates.status.value)
    }

    @Test
    fun `reset clears the consent, and a check stamped after it does not bring it back`() = runTest {
        val (rig, updates) = rig(asked)
        rig.server.gate = CompletableDeferred()
        updates.checkNow()
        advanceUntilIdle()
        rig.repository.reset()
        rig.server.gate!!.complete(Unit)
        advanceUntilIdle()
        assertFalse(rig.settings.updateCheckAsked)
        assertFalse(rig.settings.updateCheck)
        // A check started after the reset only writes its time.
        updates.checkNow()
        advanceUntilIdle()
        assertEquals(ReceiverSettings(updateLastCheckEpochMs = rig.clock.nowEpochMs()), rig.settings)
        rig.clock.advanceMs(UpdateCheck.INTERVAL_MS * 2)
        updates.tick()
        advanceUntilIdle()
        assertEquals(2, rig.server.requests)
    }
}
