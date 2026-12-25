package fr.lunacreatoris.moonie.aircast.probe

import android.app.Application
import androidx.test.core.app.ApplicationProvider
import fr.lunacreatoris.moonie.aircast.testing.FakeNativeApi
import org.json.JSONObject
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import kotlin.test.assertFalse

/** Breaker tests: hostile nonces sent to the probe. */
@RunWith(RobolectricTestRunner::class)
class BreakProbeNonceTest {
    private val app: Application = ApplicationProvider.getApplicationContext()

    @Test
    fun `break a long nonce is never cut inside a character`() {
        // Expected: the echoed nonce is cut on a code point boundary, so the answer stays valid UTF-16 and UTF-8.
        val nonce = "a" + "\uD83D\uDE00".repeat(40)
        val echoed = JSONObject(ProbeReport.build(app, nonce, FakeNativeApi(), emptyList())).getString("nonce")
        assertFalse(echoed.isNotEmpty() && Character.isHighSurrogate(echoed.last()), "nonce ends in half a character")
    }
}
