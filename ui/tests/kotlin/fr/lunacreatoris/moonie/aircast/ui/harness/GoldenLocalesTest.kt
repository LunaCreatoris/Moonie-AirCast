package fr.lunacreatoris.moonie.aircast.ui.harness

import androidx.compose.ui.res.stringResource
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.v2.runComposeUiTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment

/**
 * The locales the layout checks run in: the list Gradle passes, and the locale switch every locale's check runs
 * in. Framework strings stand in for the app's translations, which the module may not hold yet:
 * android.R.string.cancel is translated in every language.
 */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class GoldenLocalesTest {
    private fun cancel(): String = RuntimeEnvironment.getApplication().getString(android.R.string.cancel)

    @Test
    fun `the property is parsed in order`() {
        assertEquals(
            listOf(GoldenLocale("fr", "fr"), GoldenLocale("pt-BR", "pt-rBR"), GoldenLocale("id", "in")),
            GoldenLocale.parse("fr=fr, pt-BR=pt-rBR,id=in,"),
        )
        assertEquals(emptyList<GoldenLocale>(), GoldenLocale.parse(""))
    }

    @Test
    fun `malformed entries are refused`() {
        for (bad in listOf("fr", "fr=fr=fr", "FR=fr", "pt-BR=pt-BR", "fr=", "../x=fr")) {
            assertThrows(IllegalArgumentException::class.java) { GoldenLocale.parse(bad) }
        }
    }

    @Test
    fun `the harness reads the list Gradle passes from config locales`() {
        // Whatever the list holds, it parses; an empty list records English only.
        GoldenHarness.locales
    }

    @Test
    fun `the locale switch reaches the resources and is undone`() {
        assertEquals("Cancel", cancel())
        assertEquals("Annuler", GoldenHarness.inLocale("fr") { cancel() })
        assertEquals("Cancelar", GoldenHarness.inLocale("pt-rBR") { cancel() })
        assertEquals("Batal", GoldenHarness.inLocale("in") { cancel() })
        assertEquals("Cancel", cancel())
    }

    @Test
    fun `the locale is undone when the block fails`() {
        assertThrows(IllegalStateException::class.java) { GoldenHarness.inLocale("de") { error("boom") } }
        assertEquals("Cancel", cancel())
    }

    @Test
    fun `composed content reads the switched locale`() {
        var seen = ""
        GoldenHarness.inLocale("ru") {
            runComposeUiTest {
                setContent { seen = stringResource(android.R.string.cancel) }
                waitForIdle()
            }
        }
        assertEquals("Отмена", seen)
    }
}
