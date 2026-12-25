package fr.lunacreatoris.moonie.aircast.ui.screens.info

import androidx.activity.ComponentActivity
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.pressKey
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastInks
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import fr.lunacreatoris.moonie.aircast.ui.theme.Inks
import fr.lunacreatoris.moonie.aircast.ui.theme.LocalInks
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import java.io.File

@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class InfoScreensTest {
    @get:Rule
    val compose = createAndroidComposeRule<ComponentActivity>()

    @Before
    fun keyMode() = TvInput.useKeyMode()

    private fun show(content: @Composable () -> Unit) {
        compose.setContent { TvInput.KeyMode { AircastTheme { content() } } }
        compose.waitForIdle()
    }

    /** The remote's Back key, as the activity receives it. */
    private fun pressSystemBack() {
        compose.runOnUiThread { compose.activity.onBackPressedDispatcher.onBackPressed() }
        compose.waitForIdle()
    }

    /** The repository root: the first folder above the working folder that holds settings.gradle.kts. */
    private fun repoRoot(): File {
        val start = checkNotNull(System.getProperty("user.dir"))
        var dir: File? = File(start).absoluteFile
        while (dir != null && !File(dir, "settings.gradle.kts").isFile) dir = dir.parentFile
        return checkNotNull(dir) { "no repository root above $start" }
    }

    /** The repository's LICENSE. */
    private fun repoLicence(): File = File(repoRoot(), "LICENSE")

    /** llhttp's own licence file, in the vendored UxPlay source the native engine links it from. */
    private fun vendoredLlhttpLicence(): File =
        listOf("native", "third_party", "UxPlay", "lib", "llhttp", "LICENSE-MIT").fold(repoRoot()) { dir, part -> File(dir, part) }

    @Test
    fun `the packaged llhttp notice is the vendored upstream licence, byte for byte`() {
        val upstream = vendoredLlhttpLicence()
        assertTrue("$upstream exists (git submodule update --init)", upstream.isFile)
        val packaged = compose.activity.resources.openRawResource(fr.lunacreatoris.moonie.aircast.ui.R.raw.aircast_llhttp_licence)
            .use { it.readBytes() }
        assertTrue(upstream.readBytes().contentEquals(packaged))
    }

    @Test
    fun `the full text is the app's licence, then each bundled notice under its component's name`() {
        val full = LicenceText.full(compose.activity.resources)
        val licence = repoLicence().readText()
        val llhttp = vendoredLlhttpLicence().readText()
        assertTrue(full.startsWith(licence))
        assertEquals(licence + "\n\nllhttp\n\n" + llhttp, full)
    }

    @Test
    fun `the packaged licence text is the repository's LICENSE, byte for byte`() {
        val packaged = compose.activity.resources.openRawResource(fr.lunacreatoris.moonie.aircast.ui.R.raw.aircast_licence)
            .use { it.readBytes() }
        assertTrue(packaged.isNotEmpty())
        assertTrue(repoLicence().readBytes().contentEquals(packaged))
        assertEquals(repoLicence().readText(), LicenceText.read(compose.activity.resources))
    }

    @Test
    fun `the back link and the Back key leave every info screen`() {
        val screens: List<Pair<String, @Composable (() -> Unit) -> Unit>> = listOf(
            "diagnostics" to { back -> DiagnosticsScreen(InfoFixtures.DIAGNOSTICS, back) },
            "source" to { back -> SourceScreen(back) },
            "licence" to { back -> LicenceScreen({}, back) },
            "licence text" to { back -> LicenceTextScreen("text", back) },
            "credits" to { back -> CreditsScreen(back) },
        )
        var backs = 0
        var index by mutableStateOf(0)
        show { screens[index].second { backs++ } }
        for ((i, entry) in screens.withIndex()) {
            val name = entry.first
            compose.runOnUiThread { index = i }
            compose.waitForIdle()
            backs = 0
            compose.onNodeWithText(if (name == "licence text") "Licence" else "Settings").performClick()
            compose.waitForIdle()
            assertEquals("$name: back link", 1, backs)
            pressSystemBack()
            assertEquals("$name: Back key", 2, backs)
        }
    }

    @Test
    fun `the credits name every bundled component`() {
        show { CreditsScreen({}) }
        BundledSoftware.forEach { (name, _) ->
            val nodes = compose.onAllNodesWithText(name, substring = true).fetchSemanticsNodes()
            assertTrue("$name is credited", nodes.isNotEmpty())
        }
    }

    @Test
    fun `the credits name the Moon photograph's source, never with a logo`() {
        show { CreditsScreen({}) }
        compose.onNodeWithText("NASA/Goddard/Arizona State University").assertExists()
        compose.onNodeWithText("The Moon photograph behind the home screen.").assertExists()
    }

    @Test
    fun `a scroll panel's text takes the chalk inks while it has the focus, the ground's otherwise`() {
        val seen = mutableListOf<Inks>()
        val panel = FocusRequester()
        val other = FocusRequester()
        var focusOther by mutableStateOf(false)
        show {
            Column {
                ScrollPanel(ScrollState(0), lineHeight = 26.mpx, stepLines = 1, focusRequester = panel) {
                    val inks = LocalInks.current
                    SideEffect { seen += inks }
                }
                Box(Modifier.focusRequester(other).focusable())
            }
            LaunchedEffect(focusOther) { if (focusOther) other.requestFocus() else panel.requestFocus() }
        }
        assertEquals(AircastInks.OnChalk, seen.last())
        compose.runOnUiThread { focusOther = true }
        compose.waitForIdle()
        assertEquals(AircastInks.OnGround, seen.last())
    }

    @Test
    fun `Done on Source goes back and has the focus`() {
        var backs = 0
        show { SourceScreen({ backs++ }) }
        compose.onNodeWithText("Done").assertIsFocused().performClick()
        assertEquals(1, backs)
    }

    @Test
    fun `the licence lists every bundled component with its SPDX licence`() {
        val expected = listOf(
            "UxPlay" to "GPL-3.0",
            "OpenSSL" to "Apache-2.0",
            "libplist" to "LGPL-2.1",
            "Apple ALAC" to "Apache-2.0",
            "Material Symbols" to "Apache-2.0",
            "Ms Madi" to "OFL-1.1",
            "Bricolage Grotesque" to "OFL-1.1",
            "Nunito Sans" to "OFL-1.1",
            "IBM Plex Mono" to "OFL-1.1",
            "llhttp" to "MIT",
        )
        assertEquals(expected, BundledSoftware)
        show { LicenceScreen(onReadFullText = {}, onBack = {}) }
        for ((component, _) in expected) compose.onNodeWithText(component).assertExists()
        assertEquals(3, compose.onAllNodesWithText("Apache-2.0").fetchSemanticsNodes().size)
    }

    @Test
    fun `Read the full text opens the licence text, and Back returns to the summary first`() {
        var backs = 0
        show { LicenceRoute({ backs++ }) }
        compose.onNodeWithText("Read the full text").assertIsFocused().performClick()
        compose.waitForIdle()
        compose.onNodeWithTag(LicenceTags.FULL_TEXT).assertIsFocused()
        compose.onNodeWithText("GNU GENERAL PUBLIC LICENSE", substring = true).assertExists()
        compose.onNodeWithText("Copyright Fedor Indutny", substring = true).assertExists()
        pressSystemBack()
        assertEquals(0, backs)
        compose.onNodeWithText("Read the full text").assertIsFocused()
        pressSystemBack()
        assertEquals(1, backs)
    }

    @Test
    fun `the full text's back link returns to the summary`() {
        var backs = 0
        show { LicenceRoute({ backs++ }) }
        compose.onNodeWithText("Read the full text").performClick()
        compose.onNodeWithText("Licence").performClick()
        compose.waitForIdle()
        compose.onNodeWithText("Read the full text").assertExists()
        assertEquals(0, backs)
    }

    @Test
    fun `the logs start at the newest line and scroll back with up, forward with down`() {
        val scroll = ScrollState(0)
        show { DiagnosticsScreen(InfoFixtures.DIAGNOSTICS, {}, logsScroll = scroll) }
        val logs = compose.onNodeWithTag(DiagnosticsTags.LOGS)
        logs.assertIsFocused()
        assertEquals(0, scroll.value)
        assertTrue("the fixture logs overflow the panel", scroll.maxValue > 0)

        logs.performKeyInput { pressKey(Key.DirectionUp) }
        compose.waitForIdle()
        val oneStep = scroll.value
        assertTrue(oneStep > 0)
        logs.performKeyInput { pressKey(Key.DirectionDown) }
        compose.waitForIdle()
        assertEquals(0, scroll.value)

        repeat(50) { logs.performKeyInput { pressKey(Key.DirectionUp) } }
        compose.waitForIdle()
        assertEquals(scroll.maxValue, scroll.value)
    }

    @Test
    fun `down at the newest line does not move the logs, and leaves them focused`() {
        val scroll = ScrollState(0)
        show { DiagnosticsScreen(InfoFixtures.DIAGNOSTICS, {}, logsScroll = scroll) }
        val logs = compose.onNodeWithTag(DiagnosticsTags.LOGS)
        logs.performKeyInput { pressKey(Key.DirectionDown) }
        compose.waitForIdle()
        assertEquals(0, scroll.value)
        logs.assertIsFocused()
    }

    @Test
    fun `the licence text scrolls down and back up with the remote`() {
        val scroll = ScrollState(0)
        show { LicenceTextScreen(repoLicence().readText(), {}, scroll = scroll) }
        val panel = compose.onNodeWithTag(LicenceTags.FULL_TEXT)
        panel.assertIsFocused()
        panel.performKeyInput { pressKey(Key.DirectionDown) }
        panel.performKeyInput { pressKey(Key.DirectionDown) }
        compose.waitForIdle()
        val two = scroll.value
        assertTrue(two > 0)
        panel.performKeyInput { pressKey(Key.DirectionUp) }
        compose.waitForIdle()
        assertTrue(scroll.value in 1 until two)
    }

    @Test
    fun `diagnostics state the overlay permission and the bundled decoder`() {
        show { DiagnosticsScreen(InfoFixtures.DIAGNOSTICS_OVERLAY_MISSING, {}) }
        compose.onNodeWithText("Not granted").assertExists()
        compose.onNodeWithText("ALAC bundled").assertExists()
        compose.onNodeWithText("H.264 hw").assertExists()
        compose.onNodeWithText("Announced on the network").assertExists()
        compose.onNodeWithText("Ethernet \u00b7 192.0.2.42").assertExists()
        compose.onNodeWithText("SHIELD \u00b7 Android 11").assertExists()
    }
}
