package fr.lunacreatoris.moonie.aircast.core.ui

import kotlin.test.Test
import kotlin.test.assertNotNull

/** Breaker tests: receiver names the rename screen must refuse. */
class BreakNameTest {
    @Test
    fun `break a name holding a NUL character is refused`() {
        // Expected: NUL ends the name in the native C strings (an empty name fails nativeCreate), so it is refused.
        assertNotNull(Reducers.validateName("Living\u0000room"))
        assertNotNull(Reducers.validateName("\u0000"))
    }

    @Test
    fun `break a name of only invisible characters is refused as empty`() {
        // Expected: zero-width spaces and joiners show nothing on the client, so such a name counts as empty.
        assertNotNull(Reducers.validateName("\u200B\u200B"))
        assertNotNull(Reducers.validateName("\u200D\uFEFF"))
    }

    @Test
    fun `break a name holding control characters is refused`() {
        // Expected: a control character (bell, escape, line feed inside the name) cannot be announced over mDNS.
        assertNotNull(Reducers.validateName("Den\u0007"))
        assertNotNull(Reducers.validateName("Den\nTV"))
    }
}
