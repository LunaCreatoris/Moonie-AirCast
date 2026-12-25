package fr.lunacreatoris.moonie.aircast.core.update

/**
 * The optional update check: the one connection the app may make beyond the local network, off until the user
 * says yes. It asks GitHub for the latest published release of the public repository and compares its tag with
 * the running version. It never downloads or installs anything, and nothing the server sends is shown except the
 * version digits it parsed.
 *
 * Everything here is pure; the HTTP exchange and the JSON reading live in the app and come in as parameters.
 */
object UpdateCheck {
    /** The public repository, a constant: a release published on a fork can never be offered. */
    const val REPOSITORY: String = "LunaCreatoris/Moonie-AirCast"

    const val API_URL: String = "https://api.github.com/repos/$REPOSITORY/releases/latest"

    const val RELEASE_PAGE_PREFIX: String = "https://github.com/$REPOSITORY/releases/"

    /** The page the release screen points to: always the latest release, never an address from the server. */
    const val LATEST_RELEASE_PAGE: String = RELEASE_PAGE_PREFIX + "latest"

    /** Time between two automatic checks: 24 h. */
    const val INTERVAL_MS: Long = 86_400_000L

    /** How often the running service asks whether a check is due: 1 h. */
    const val TICK_MS: Long = 3_600_000L

    /** Deadline of the whole exchange, a slow trickle included. */
    const val TIMEOUT_MS: Long = 10_000L

    /** The largest answer read, in bytes (1 MiB); a release answer is a few kilobytes. */
    const val ANSWER_LIMIT: Int = 1 shl 20

    /** The User-Agent GitHub asks for: the app and its version, nothing about the device. */
    fun userAgent(version: String): String = "Moonie-AirCast/$version"

    /**
     * Whether a check started by [trigger] runs now. A manual check always runs. An automatic one runs only once
     * the user answered the question ([asked]) and left the switch on ([enabled]); a timer check also waits
     * [INTERVAL_MS] since the last one. A last check in the future (the wall clock went back) or negative
     * (unreadable) counts as no check, so the check is never silenced for good.
     */
    fun isDue(trigger: UpdateTrigger, asked: Boolean, enabled: Boolean, lastCheckEpochMs: Long?, nowEpochMs: Long): Boolean =
        when (trigger) {
            UpdateTrigger.Manual -> true
            UpdateTrigger.Launch -> asked && enabled
            UpdateTrigger.Timer -> asked && enabled && (
                lastCheckEpochMs == null || lastCheckEpochMs < 0 || lastCheckEpochMs > nowEpochMs ||
                    nowEpochMs - lastCheckEpochMs >= INTERVAL_MS
                )
        }

    /**
     * What [answer] means for the [running] version. [read] turns a 200 body into its fields (null when it is
     * not a release object). No release published yet (404) is the latest; any other status, a redirect
     * included, fails. A body over [ANSWER_LIMIT] fails before it is read. Failure reasons are fixed words,
     * never server text.
     */
    fun outcome(answer: UpdateTransport, running: String, read: (ByteArray) -> ReleaseFields?): UpdateOutcome {
        val body = when (answer) {
            is UpdateTransport.Failure -> return UpdateOutcome.Failed(answer.reason)
            is UpdateTransport.Response -> when (answer.status) {
                200 -> answer.body
                404 -> return UpdateOutcome.Latest
                else -> return UpdateOutcome.Failed("HTTP ${answer.status}")
            }
        }
        if (body.size > ANSWER_LIMIT) return UpdateOutcome.Failed("answer too large")
        val fields = read(body) ?: return UpdateOutcome.Failed("malformed answer")
        val release = fields.tag?.let(ReleaseVersion::parse) ?: return UpdateOutcome.Failed("unreadable tag")
        val current = ReleaseVersion.parse(running) ?: return UpdateOutcome.Failed("unreadable running version")
        return if (release > current) UpdateOutcome.Newer(release.toString()) else UpdateOutcome.Latest
    }
}

/** A release version, MAJOR.MINOR.PATCH. */
data class ReleaseVersion(val major: Int, val minor: Int, val patch: Int) : Comparable<ReleaseVersion> {
    override fun compareTo(other: ReleaseVersion): Int =
        compareValuesBy(this, other, ReleaseVersion::major, ReleaseVersion::minor, ReleaseVersion::patch)

    override fun toString(): String = "$major.$minor.$patch"

    companion object {
        private const val MAX_GROUP_CHARS = 9

        /**
         * The version in [tag]: an optional lowercase `v`, then exactly three dot-separated groups of 1 to 9
         * ASCII digits (leading zeros allowed). Anything else, Unicode digits and spaces included, is null.
         */
        fun parse(tag: String): ReleaseVersion? {
            val groups = tag.removePrefix("v").split('.')
            if (groups.size != 3) return null
            if (groups.any { g -> g.isEmpty() || g.length > MAX_GROUP_CHARS || g.any { it !in '0'..'9' } }) return null
            // Nine ASCII digits always fit an Int.
            return ReleaseVersion(groups[0].toInt(), groups[1].toInt(), groups[2].toInt())
        }
    }
}

/** What started a check. */
enum class UpdateTrigger {
    /** The app started. */
    Launch,

    /** The hourly timer of the running service. */
    Timer,

    /** The user pressed Check now. */
    Manual,
}

/** The fields read from the release answer; [tag] is null when `tag_name` is missing or not a string. */
data class ReleaseFields(val tag: String?)

/** What the HTTP exchange gave. */
sealed interface UpdateTransport {
    /** An answer with its [status]; [body] is empty unless the status is 200. */
    class Response(val status: Int, val body: ByteArray) : UpdateTransport

    /** No usable answer; [reason] is fixed words or a class name, never a message that could carry the address. */
    data class Failure(val reason: String) : UpdateTransport
}

/** The result of one check. */
sealed interface UpdateOutcome {
    /** A newer release, [version] as parsed ("1.2.3"). */
    data class Newer(val version: String) : UpdateOutcome

    /** This is the latest version, or nothing is published yet. */
    data object Latest : UpdateOutcome

    data class Failed(val reason: String) : UpdateOutcome
}
