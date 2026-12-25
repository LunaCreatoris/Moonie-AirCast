package fr.lunacreatoris.moonie.aircast.update

import fr.lunacreatoris.moonie.aircast.core.update.UpdateCheck
import fr.lunacreatoris.moonie.aircast.core.update.UpdateTransport
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.async
import kotlinx.coroutines.withTimeoutOrNull
import java.io.ByteArrayOutputStream
import java.net.HttpURLConnection
import java.net.SocketTimeoutException
import java.net.URL
import java.util.concurrent.atomic.AtomicReference

/**
 * Asks [url] (the GitHub API's latest release of the repository) for its answer, once per call, and hands the raw
 * status and body to core's update check. It sends nothing about the device or its user: a fixed Accept, a fixed
 * Accept-Language and the app's version as User-Agent, no cookie, no credential. It follows no redirect, reads at
 * most [limit] bytes and gives up after [timeoutMs] for the whole exchange, a trickling answer included.
 *
 * A failure is told by fixed words or the exception's class name, never its message: a message may carry the
 * host or the address, and failure reasons are logged.
 */
class UpdateFetcher(
    val url: String = UpdateCheck.API_URL,
    private val version: String,
    val timeoutMs: Long = UpdateCheck.TIMEOUT_MS,
    val limit: Int = UpdateCheck.ANSWER_LIMIT,
) {
    suspend fun fetch(): UpdateTransport {
        val connection = AtomicReference<HttpURLConnection?>(null)
        val deadline = System.nanoTime() + timeoutMs * NANOS_PER_MS
        // The exchange runs outside the caller's scope: a blocked DNS lookup or read cannot hold the caller past the
        // deadline. At the deadline the connection is closed, which makes a blocked read throw and ends the thread;
        // whatever it returns after that is dropped.
        val exchange = CoroutineScope(SupervisorJob() + Dispatchers.IO).async { exchange(deadline, connection) }
        val answer = withTimeoutOrNull(timeoutMs) { exchange.await() }
        if (answer == null) {
            exchange.cancel()
            connection.get()?.let { runCatching { it.disconnect() } }
            return UpdateTransport.Failure(TIMEOUT)
        }
        return answer
    }

    private fun exchange(
        deadline: Long,
        holder: AtomicReference<HttpURLConnection?>,
    ): UpdateTransport {
        val connection = URL(url).openConnection() as HttpURLConnection
        holder.set(connection)
        return try {
            connection.requestMethod = "GET"
            connection.instanceFollowRedirects = false
            connection.doInput = true
            connection.connectTimeout = timeLeftMs(deadline)
            connection.readTimeout = timeLeftMs(deadline)
            connection.setRequestProperty("Accept", "application/vnd.github+json")
            connection.setRequestProperty("Accept-Language", "en")
            connection.setRequestProperty("User-Agent", UpdateCheck.userAgent(version))
            // useCaches keeps its default: the app installs no response cache (a test checks the sources), and
            // turning it off would make the JVM's client add Cache-Control and Pragma headers of its own.
            val status = connection.responseCode
            if (status != HttpURLConnection.HTTP_OK) return UpdateTransport.Response(status, ByteArray(0))
            if (connection.contentLengthLong > limit) return UpdateTransport.Failure(TOO_LARGE)
            readBounded(connection, deadline) ?: UpdateTransport.Failure(TOO_LARGE)
        } catch (e: SocketTimeoutException) {
            UpdateTransport.Failure(TIMEOUT)
        } catch (e: Exception) {
            UpdateTransport.Failure(e.javaClass.simpleName)
        } finally {
            runCatching { connection.disconnect() }
        }
    }

    /** The body, or null as soon as it grows past [limit] (a missing or false Content-Length, a chunked answer). */
    private fun readBounded(
        connection: HttpURLConnection,
        deadline: Long,
    ): UpdateTransport? {
        val body = ByteArrayOutputStream()
        val buffer = ByteArray(CHUNK)
        connection.inputStream.use { input ->
            while (true) {
                connection.readTimeout = timeLeftMs(deadline)
                val n = input.read(buffer)
                if (n < 0) break
                if (body.size() + n > limit) return null
                body.write(buffer, 0, n)
            }
        }
        return UpdateTransport.Response(HttpURLConnection.HTTP_OK, body.toByteArray())
    }

    /** What is left before [deadline], at least 1 ms (0 would mean no timeout at all). */
    private fun timeLeftMs(deadline: Long): Int {
        val left = (deadline - System.nanoTime()) / NANOS_PER_MS
        if (left <= 0) throw SocketTimeoutException()
        return left.coerceAtMost(Int.MAX_VALUE.toLong()).toInt()
    }

    private companion object {
        const val NANOS_PER_MS = 1_000_000L
        const val CHUNK = 8192
        const val TIMEOUT = "timeout"
        const val TOO_LARGE = "answer too large"
    }
}
