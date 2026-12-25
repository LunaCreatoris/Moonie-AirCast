package fr.lunacreatoris.moonie.aircast.update

import fr.lunacreatoris.moonie.aircast.core.update.UpdateCheck
import fr.lunacreatoris.moonie.aircast.core.update.UpdateTransport
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Test
import java.io.InputStream
import java.io.OutputStream
import java.net.CookieHandler
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.atomic.AtomicInteger
import kotlin.test.assertEquals
import kotlin.test.assertIs
import kotlin.test.assertTrue

/**
 * The update fetcher against a raw server on the loopback address: what it sends, and how it stops on a redirect,
 * an oversized, slow or silent answer. The production address stays the HTTPS constant; these tests give a
 * loopback `http://` address instead.
 */
class UpdateFetcherTest {
    /** One request as the server read it: the request line, then the headers in order. */
    private class Request(
        val line: String,
        val headers: List<Pair<String, String>>,
    )

    /** A server on 127.0.0.1 that answers every connection with [answer]. */
    private class LoopbackServer(
        private val answer: (Request, OutputStream) -> Unit,
    ) : AutoCloseable {
        private val socket = ServerSocket(0, 8, InetAddress.getLoopbackAddress())
        private val clients = CopyOnWriteArrayList<Socket>()
        val requests = CopyOnWriteArrayList<Request>()
        val connections = AtomicInteger()
        val url = "http://127.0.0.1:${socket.localPort}/repos/releases/latest"

        init {
            Thread {
                while (!socket.isClosed) {
                    val client = runCatching { socket.accept() }.getOrNull() ?: break
                    connections.incrementAndGet()
                    clients += client
                    Thread {
                        runCatching {
                            val request = readRequest(client.getInputStream())
                            requests += request
                            answer(request, client.getOutputStream())
                        }
                    }.apply { isDaemon = true }.start()
                }
            }.apply { isDaemon = true }.start()
        }

        override fun close() {
            socket.close()
            clients.forEach { runCatching { it.close() } }
        }

        private fun readRequest(input: InputStream): Request {
            val lines = mutableListOf<String>()
            val line = StringBuilder()
            while (true) {
                val c = input.read()
                if (c < 0) break
                if (c == '\n'.code) {
                    val text = line.toString().removeSuffix("\r")
                    line.clear()
                    if (text.isEmpty()) break
                    lines += text
                } else {
                    line.append(c.toChar())
                }
            }
            val headers = lines.drop(1).map { it.substringBefore(':') to it.substringAfter(':').trim() }
            return Request(lines.firstOrNull().orEmpty(), headers)
        }
    }

    private val servers = mutableListOf<LoopbackServer>()

    private fun server(answer: (Request, OutputStream) -> Unit) = LoopbackServer(answer).also { servers += it }

    @After
    fun tearDown() = servers.forEach { it.close() }

    private fun OutputStream.head(
        status: String,
        vararg headers: String,
    ) {
        write(("HTTP/1.1 $status\r\n" + headers.joinToString("") { "$it\r\n" } + "\r\n").toByteArray(Charsets.US_ASCII))
        flush()
    }

    private fun fetch(
        url: String,
        timeoutMs: Long = UpdateCheck.TIMEOUT_MS,
    ): UpdateTransport = runBlocking { UpdateFetcher(url = url, version = "0.1.0", timeoutMs = timeoutMs).fetch() }

    private val limit = UpdateCheck.ANSWER_LIMIT

    @Test
    fun `the request carries only the fixed headers and no cookie, credential or cache header`() {
        val cookiesBefore = CookieHandler.getDefault()
        val body = """{"tag_name":"v0.2.0"}""".toByteArray()
        val server =
            server { _, out ->
                out.head("200 OK", "Content-Length: ${body.size}", "Set-Cookie: id=1", "Connection: close")
                out.write(body)
                out.flush()
                out.close()
            }
        val answer = assertIs<UpdateTransport.Response>(fetch(server.url))
        assertEquals(200, answer.status)
        assertEquals(body.toList(), answer.body.toList())
        // A second check sends no cookie back either, the one the first answer set included.
        assertIs<UpdateTransport.Response>(fetch(server.url))

        val seen = server.requests.map { request -> request.line + " " + request.headers.map { it.first } }
        assertEquals(2, seen.size, "requests: $seen")
        for (request in server.requests) {
            assertEquals("GET /repos/releases/latest HTTP/1.1", request.line)
            val names = request.headers.map { it.first.lowercase() }
            assertEquals(names.toSet().size, names.size, "a header sent twice: $names")
            val allowed = setOf("accept", "accept-language", "user-agent", "host", "connection", "accept-encoding")
            assertTrue(allowed.containsAll(names), "unexpected headers: ${names - allowed}")
            val values = request.headers.associate { it.first.lowercase() to it.second }
            assertEquals("application/vnd.github+json", values["accept"])
            assertEquals("en", values["accept-language"])
            assertEquals("Moonie-AirCast/0.1.0", values["user-agent"])
        }
        assertEquals(cookiesBefore, CookieHandler.getDefault(), "the fetcher installs no cookie handler")
    }

    @Test
    fun `a redirect is never followed and comes back as it is`() {
        val elsewhere = server { _, out -> out.head("200 OK", "Content-Length: 0") }
        for (status in listOf("301 Moved Permanently", "302 Found", "307 Temporary Redirect", "308 Permanent Redirect")) {
            val server = server { _, out -> out.head(status, "Location: ${elsewhere.url}", "Content-Length: 0") }
            val answer = assertIs<UpdateTransport.Response>(fetch(server.url))
            assertEquals(status.substringBefore(' ').toInt(), answer.status)
            assertEquals(0, answer.body.size)
        }
        assertEquals(0, elsewhere.connections.get(), "the redirect target was contacted")
    }

    @Test
    fun `a 404 and any other status come back without their body`() {
        for (status in listOf("404 Not Found", "403 Forbidden", "500 Internal Server Error", "503 Service Unavailable")) {
            val server =
                server { _, out ->
                    out.head(status, "Content-Length: 5")
                    out.write("hello".toByteArray())
                    out.flush()
                }
            val answer = assertIs<UpdateTransport.Response>(fetch(server.url))
            assertEquals(status.substringBefore(' ').toInt(), answer.status)
            assertEquals(0, answer.body.size)
        }
    }

    @Test
    fun `an announced length over the limit fails without reading the body`() {
        val server =
            server { _, out ->
                out.head("200 OK", "Content-Length: ${limit + 1}")
                // The body never comes: the fetcher must not wait for it.
                Thread.sleep(30_000)
            }
        val started = System.nanoTime()
        assertEquals(UpdateTransport.Failure("answer too large"), fetch(server.url))
        assertTrue(System.nanoTime() - started < 5_000_000_000L, "the fetcher waited for the body")
    }

    @Test
    fun `a chunked answer past the limit fails`() {
        val server =
            server { _, out ->
                out.head("200 OK", "Transfer-Encoding: chunked")
                val chunk = ByteArray(8192) { 'a'.code.toByte() }
                repeat(limit / chunk.size + 2) {
                    out.write("2000\r\n".toByteArray())
                    out.write(chunk)
                    out.write("\r\n".toByteArray())
                }
                out.write("0\r\n\r\n".toByteArray())
                out.flush()
            }
        assertEquals(UpdateTransport.Failure("answer too large"), fetch(server.url))
    }

    @Test
    fun `a body without a length past the limit fails`() {
        val server =
            server { _, out ->
                out.head("200 OK", "Connection: close")
                out.write(ByteArray(limit + 1))
                out.flush()
                out.close()
            }
        assertEquals(UpdateTransport.Failure("answer too large"), fetch(server.url))
    }

    @Test
    fun `an answer of exactly the limit is read whole`() {
        val server =
            server { _, out ->
                out.head("200 OK", "Content-Length: $limit")
                out.write(ByteArray(limit) { 'x'.code.toByte() })
                out.flush()
            }
        val answer = assertIs<UpdateTransport.Response>(fetch(server.url))
        assertEquals(200, answer.status)
        assertEquals(limit, answer.body.size)
    }

    @Test
    fun `a trickling answer is cut at the deadline`() {
        val server =
            server { _, out ->
                out.head("200 OK", "Content-Length: 100")
                repeat(100) {
                    out.write('x'.code)
                    out.flush()
                    Thread.sleep(500)
                }
            }
        val started = System.nanoTime()
        assertEquals(UpdateTransport.Failure("timeout"), fetch(server.url, timeoutMs = 1_000))
        val elapsedMs = (System.nanoTime() - started) / 1_000_000
        assertTrue(elapsedMs < 1_500, "took $elapsedMs ms")
    }

    @Test
    fun `a server that never answers is cut at the deadline`() {
        val server = server { _, _ -> Thread.sleep(30_000) }
        val started = System.nanoTime()
        assertEquals(UpdateTransport.Failure("timeout"), fetch(server.url, timeoutMs = 1_000))
        val elapsedMs = (System.nanoTime() - started) / 1_000_000
        assertTrue(elapsedMs < 1_500, "took $elapsedMs ms")
    }

    @Test
    fun `a refused connection fails with the exception's class name only`() {
        val port = ServerSocket(0, 1, InetAddress.getLoopbackAddress()).use { it.localPort }
        val answer = assertIs<UpdateTransport.Failure>(fetch("http://127.0.0.1:$port/x"))
        assertEquals("ConnectException", answer.reason)
        assertTrue("127.0.0.1" !in answer.reason && "$port" !in answer.reason)
    }

    @Test
    fun `the production address is the HTTPS API of the repository`() {
        val fetcher = UpdateFetcher(version = "0.1.0")
        assertEquals(UpdateCheck.API_URL, fetcher.url)
        assertTrue(fetcher.url.startsWith("https://api.github.com/"))
        assertEquals(UpdateCheck.TIMEOUT_MS, fetcher.timeoutMs)
        assertEquals(UpdateCheck.ANSWER_LIMIT, fetcher.limit)
    }
}
