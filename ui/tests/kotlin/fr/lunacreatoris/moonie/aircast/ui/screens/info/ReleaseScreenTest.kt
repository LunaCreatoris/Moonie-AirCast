package fr.lunacreatoris.moonie.aircast.ui.screens.info

import androidx.activity.ComponentActivity
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.assertTextEquals
import androidx.compose.ui.test.junit4.v2.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.pressKey
import fr.lunacreatoris.moonie.aircast.core.ui.AppLinks
import fr.lunacreatoris.moonie.aircast.ui.harness.TvInput
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastTheme
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import java.io.File

/** The screen of a newer version: the latest release's fixed page, as a QR code and as text. */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class ReleaseScreenTest {
    @get:Rule
    val compose = createAndroidComposeRule<ComponentActivity>()

    @Before
    fun keyMode() = TvInput.useKeyMode()

    private var backs = 0

    private fun show() {
        compose.setContent { TvInput.KeyMode { AircastTheme { ReleaseScreen("9.0.0", onBack = { backs++ }) } } }
        compose.waitForIdle()
    }

    @Test
    fun `it names the version and shows the latest release's page only`() {
        show()
        compose.onNodeWithText("Version 9.0.0 is available").assertExists()
        compose.onNodeWithTag(ReleaseTags.ADDRESS).assertTextEquals("github.com/LunaCreatoris/Moonie-AirCast/releases/latest")
        compose.onNodeWithContentDescription("QR code of github.com/LunaCreatoris/Moonie-AirCast/releases/latest").assertExists()
        assertTrue(AppLinks.RELEASE_LATEST_URL.endsWith(AppLinks.RELEASE_LATEST_LABEL))
    }

    @Test
    fun `Done has the focus and goes back`() {
        show()
        compose.onNodeWithTag(ReleaseTags.DONE).assertIsFocused()
        compose.onRoot().performKeyInput { pressKey(Key.DirectionCenter) }
        compose.waitForIdle()
        assertEquals(1, backs)
    }

    @Test
    fun `Back goes back`() {
        show()
        compose.runOnUiThread { compose.activity.onBackPressedDispatcher.onBackPressed() }
        compose.waitForIdle()
        assertEquals(1, backs)
    }

    @Test
    fun `the QR drawable encodes the same page the screen shows`() {
        // The drawable is derived by assets-derive, whose header names the address it encodes.
        val start = checkNotNull(System.getProperty("user.dir"))
        var dir: File? = File(start).absoluteFile
        while (dir != null && !File(dir, "settings.gradle.kts").isFile) dir = dir.parentFile
        val root = checkNotNull(dir) { "no repository root above $start" }
        val drawable = listOf("ui", "src", "res", "drawable", "aircast_release_qr.xml").fold(root) { d, part -> File(d, part) }
        assertTrue(drawable.readText().contains("(${AppLinks.RELEASE_LATEST_URL}), QR version"))
    }
}
