package fr.lunacreatoris.moonie.aircast.ui.harness

/** One translation of config/locales.txt: its BCP 47 [tag] and its resource [qualifier]. */
data class GoldenLocale(val tag: String, val qualifier: String) {
    init {
        require(TAG.matches(tag)) { "locale tag must look like fr or pt-BR: $tag" }
        require(QUALIFIER.matches(qualifier)) { "resource qualifier must look like fr or pt-rBR: $qualifier" }
    }

    companion object {
        private val TAG = Regex("[a-z]{2,3}(-[A-Z]{2})?")
        private val QUALIFIER = Regex("[a-z]{2,3}(-r[A-Z]{2})?")

        /** Parses the aircast.locales property Gradle passes: "tag=qualifier" entries joined by commas. */
        fun parse(property: String): List<GoldenLocale> = property
            .split(',')
            .map { it.trim() }
            .filter { it.isNotEmpty() }
            .map { entry ->
                val parts = entry.split('=')
                require(parts.size == 2) { "aircast.locales entry must be tag=qualifier: $entry" }
                GoldenLocale(parts[0], parts[1])
            }
    }
}
