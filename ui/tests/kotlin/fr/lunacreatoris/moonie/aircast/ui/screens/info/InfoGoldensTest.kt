package fr.lunacreatoris.moonie.aircast.ui.screens.info

import androidx.compose.foundation.ScrollState
import androidx.compose.ui.platform.LocalContext
import fr.lunacreatoris.moonie.aircast.ui.harness.GoldenHarness
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment

/** The info screens' goldens (prefix info-), all on fixture data. */
@RunWith(RobolectricTestRunner::class)
class InfoGoldensTest {
    /** A scroll position given in mockup pixels, as pixels of the goldens' TV (xhdpi, 2 px per dp). */
    private fun scrolledBy(mockupPx: Int): ScrollState {
        val density = RuntimeEnvironment.getApplication().resources.displayMetrics.density
        return ScrollState(initial = (mockupPx.mpx.value * density).toInt())
    }

    private val noop: () -> Unit = {}

    @Test
    fun diagnostics() = GoldenHarness.golden("info-diagnostics") { DiagnosticsScreen(InfoFixtures.DIAGNOSTICS, noop) }

    @Test
    fun `diagnostics overlay missing`() =
        GoldenHarness.golden("info-diagnostics-overlay-missing") { DiagnosticsScreen(InfoFixtures.DIAGNOSTICS_OVERLAY_MISSING, noop) }

    /** Scrolled back to the oldest lines (the panel starts at the newest). */
    @Test
    fun `diagnostics logs scrolled`() = GoldenHarness.golden("info-diagnostics-logs-scrolled") {
        DiagnosticsScreen(InfoFixtures.DIAGNOSTICS, noop, logsScroll = scrolledBy(10_000))
    }

    @Test
    fun source() = GoldenHarness.golden("info-source") { SourceScreen(noop) }

    @Test
    fun release() = GoldenHarness.golden("info-release") { ReleaseScreen("0.2.0", noop) }

    @Test
    fun licence() = GoldenHarness.golden("info-licence") { LicenceScreen(noop, noop) }

    @Test
    fun `licence full top`() = GoldenHarness.golden("info-licence-full-top") {
        LicenceTextScreen(LicenceText.full(LocalContext.current.resources), noop)
    }

    /** Twenty remote presses down (ten lines each). */
    @Test
    fun `licence full scrolled`() = GoldenHarness.golden("info-licence-full-scrolled") {
        LicenceTextScreen(LicenceText.full(LocalContext.current.resources), noop, scroll = scrolledBy(20 * 10 * 26))
    }

    /** Scrolled to the end: the bundled notices after the app's licence. */
    @Test
    fun `licence full end`() = GoldenHarness.golden("info-licence-full-end") {
        LicenceTextScreen(LicenceText.full(LocalContext.current.resources), noop, scroll = ScrollState(Int.MAX_VALUE))
    }

    @Test
    fun credits() = GoldenHarness.golden("info-credits") { CreditsScreen(noop) }
}
