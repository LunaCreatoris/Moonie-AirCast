package fr.lunacreatoris.moonie.aircast.i18n

import android.content.Context
import androidx.test.core.app.ApplicationProvider
import fr.lunacreatoris.moonie.aircast.R
import fr.lunacreatoris.moonie.aircast.testing.repoFile
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.w3c.dom.Element
import org.xmlpull.v1.XmlPullParser
import javax.xml.parsers.DocumentBuilderFactory
import kotlin.test.assertEquals

/**
 * The shipped languages follow config/locales.txt: Gradle's locale filters and the generated locale config (the
 * per-app language list of Android 13 and later) hold English and every listed locale, and the manifest uses it.
 */
@RunWith(RobolectricTestRunner::class)
class LocalesTest {
    private val androidNs = "http://schemas.android.com/apk/res/android"

    /** config/locales.txt as (tag, qualifier) pairs, English first, as the build reads it. */
    private val listed: List<Pair<String, String>> =
        listOf("en" to "en") +
            repoFile("config/locales.txt")
                .readLines(Charsets.UTF_8)
                .map { it.trim() }
                .filter { it.isNotEmpty() && !it.startsWith("#") }
                .map { line -> line.split(Regex("\\s+")).let { it[0] to it[1] } }

    @Test
    fun `the locale filters are English and the listed qualifiers`() {
        val filters = requireNotNull(System.getProperty("aircast.localeFilters")).split(',').filter { it.isNotEmpty() }
        assertEquals(listed.map { it.second }.sorted(), filters.sorted())
    }

    @Test
    fun `the generated locale config lists English and the listed tags, in order`() {
        val context = ApplicationProvider.getApplicationContext<Context>()
        val parser = context.resources.getXml(R.xml.locales_config)
        val tags = mutableListOf<String>()
        while (parser.next() != XmlPullParser.END_DOCUMENT) {
            if (parser.eventType == XmlPullParser.START_TAG && parser.name == "locale") {
                tags += requireNotNull(parser.getAttributeValue(androidNs, "name"))
            }
        }
        assertEquals(listed.map { it.first }, tags)
    }

    @Test
    fun `the manifest points at the generated locale config`() {
        val factory = DocumentBuilderFactory.newInstance().apply { isNamespaceAware = true }
        val manifest = factory.newDocumentBuilder().parse(repoFile("app/src/AndroidManifest.xml"))
        val application = manifest.getElementsByTagName("application").item(0) as Element
        assertEquals("@xml/locales_config", application.getAttributeNS(androidNs, "localeConfig"))
    }
}
