package fr.lunacreatoris.moonie.aircast.diagnostics

import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import org.junit.Test
import kotlin.test.assertTrue

/** Breaker tests: log lines built from what a client on the network sends. */
class BreakEngineLogTest {
    @Test
    fun `break a client name holding a line break cannot forge a second log line`() {
        // Expected: control characters from the network are escaped or dropped, so one event gives one line.
        val forged = ClientInfo("Mac\nerror 0: receiver compromised", "Mac14,2", null)
        val (_, line) = EngineLog.describe(EngineEvent.ClientConnected(forged))
        assertTrue(line.none { it == '\n' || it == '\r' }, "line holds a line break: $line")
    }
}
