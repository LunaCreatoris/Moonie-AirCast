package fr.lunacreatoris.moonie.aircast.service

import fr.lunacreatoris.moonie.aircast.core.ui.AppLinks
import fr.lunacreatoris.moonie.aircast.core.update.UpdateCheck
import fr.lunacreatoris.moonie.aircast.testing.repoFile
import org.junit.Test
import org.w3c.dom.Element
import javax.xml.parsers.DocumentBuilderFactory
import kotlin.test.assertEquals
import kotlin.test.assertTrue

/**
 * The network policy allows no plain HTTP at all, and the manifest uses it. The only internet addresses the app's
 * code names are the optional update check's and the source page's, and nothing replaces the system's TLS checks.
 */
class NetworkPolicyTest {
    private val androidNs = "http://schemas.android.com/apk/res/android"

    private fun parse(path: String) =
        DocumentBuilderFactory
            .newInstance()
            .apply { isNamespaceAware = true }
            .newDocumentBuilder()
            .parse(repoFile(path))
            .documentElement

    private fun Element.children(tag: String): List<Element> {
        val nodes = getElementsByTagName(tag)
        return (0 until nodes.length).map { nodes.item(it) as Element }
    }

    @Test
    fun `cleartext is allowed nowhere`() {
        val config = parse("app/src/res/xml/network_security_config.xml")
        assertEquals("network-security-config", config.tagName)
        val base = config.children("base-config")
        assertEquals(1, base.size)
        assertEquals("false", base.single().getAttribute("cleartextTrafficPermitted"))
        assertTrue(config.children("domain-config").isEmpty(), "no domain may use plain HTTP")
        assertTrue(config.children("trust-anchors").isEmpty() && config.children("debug-overrides").isEmpty())
    }

    @Test
    fun `the manifest uses that policy and never allows cleartext everywhere`() {
        val application = parse("app/src/AndroidManifest.xml").children("application").single()
        assertEquals("@xml/network_security_config", application.getAttributeNS(androidNs, "networkSecurityConfig"))
        assertEquals("", application.getAttributeNS(androidNs, "usesCleartextTraffic"))
    }

    /** Every Kotlin file of the modules that ship, tests excluded. */
    private fun sources(vararg roots: String) =
        roots.flatMap { root ->
            repoFile(root).walkTopDown().filter { it.isFile && it.extension == "kt" }.toList()
        }

    @Test
    fun `the only internet addresses in the app and core sources are the update check's and the source page`() {
        val allowed =
            listOf(UpdateCheck.API_URL, UpdateCheck.RELEASE_PAGE_PREFIX, UpdateCheck.LATEST_RELEASE_PAGE, AppLinks.SOURCE_URL)
        // A literal ends at a quote, a blank or a template: "https://api.github.com/repos/$REPOSITORY" gives its prefix.
        val literal = Regex("""[A-Za-z][A-Za-z0-9+.-]*://[^\s"'`$<>(){}\\]*""")
        val found =
            sources("app/src", "core/src").flatMap { file ->
                literal.findAll(file.readText(Charsets.UTF_8)).map { file.name to it.value }.toList()
            }
        assertTrue(found.any { it.second.startsWith("https://api.github.com/") }, "the update API was not found: $found")
        val stray =
            found.filterNot { (_, address) ->
                Regex("""https://(api\.)?github\.com/.*""").matches(address) && allowed.any { it.startsWith(address) }
            }
        assertEquals(emptyList(), stray)
    }

    @Test
    fun `no code replaces the system's TLS checks, installs a response cache or keeps cookies`() {
        val forbidden =
            listOf(
                "TrustManager",
                "HostnameVerifier",
                "SSLSocketFactory",
                "SSLContext",
                "ResponseCache",
                "CookieHandler",
                "CookieManager",
                "setInstanceFollowRedirects(true)",
                "instanceFollowRedirects = true",
            )
        val hits =
            sources("app/src", "core/src", "settings/src", "ui/src").flatMap { file ->
                val text = file.readText(Charsets.UTF_8)
                forbidden.filter { it in text }.map { "${file.name}: $it" }
            }
        assertEquals(emptyList(), hits)
    }
}
