package fr.lunacreatoris.moonie.aircast.testing

import android.view.Surface
import fr.lunacreatoris.moonie.aircast.core.Capability
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.Diagnostics
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import fr.lunacreatoris.moonie.aircast.core.PairedDevice
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverEngine
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.StreamStats
import fr.lunacreatoris.moonie.aircast.engine.Cancellable
import fr.lunacreatoris.moonie.aircast.engine.EngineEnvironment
import fr.lunacreatoris.moonie.aircast.engine.EngineThread
import fr.lunacreatoris.moonie.aircast.engine.VideoOutput
import fr.lunacreatoris.moonie.aircast.mdns.MdnsAdvertiser
import fr.lunacreatoris.moonie.aircast.nativebridge.NativeApi
import fr.lunacreatoris.moonie.aircast.nativebridge.NativeConstants
import fr.lunacreatoris.moonie.aircast.nativebridge.NativeListener
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow

/** Runs posted tasks at once on the caller's thread; delayed tasks wait for [advance] (virtual time). */
class ManualEngineThread : EngineThread {
    private var now = 0L
    private val delayed = mutableListOf<Triple<Long, Int, () -> Unit>>()
    private var seq = 0
    var shutDown = false
        private set

    override fun post(task: () -> Unit) {
        if (!shutDown) task()
    }

    override fun postDelayed(
        delayMs: Long,
        task: () -> Unit,
    ): Cancellable {
        val entry = Triple(now + delayMs, seq++, task)
        delayed += entry
        return Cancellable { delayed.remove(entry) }
    }

    /** Moves virtual time on by [ms], running every delayed task that falls due, in order. */
    fun advance(ms: Long) {
        val end = now + ms
        while (true) {
            val next = delayed.filter { it.first <= end }.minWithOrNull(compareBy({ it.first }, { it.second })) ?: break
            delayed.remove(next)
            now = next.first
            next.third()
        }
        now = end
    }

    override fun shutdown() {
        shutDown = true
    }
}

/** A [NativeApi] that records every call and answers with settable values. */
class FakeNativeApi : NativeApi {
    val calls = mutableListOf<String>()
    var loads = true
    var createResult = 42L
    var startResult = 0
    var versionText = "aircast 0.1.0; UxPlay v1.73.7; OpenSSL 3.5.10; libplist 2.8.1; arm64-v8a"
    var capabilityBits = Capability.NERD_VIDEO.bit
    var paired: Array<String> = emptyArray()
    var listener: NativeListener? = null
    val surfaces = mutableListOf<Surface?>()
    val mdnsResults = mutableListOf<Pair<Int, Boolean>>()

    /** What nativeVideoStats answers; empty like a handle of 0 until a test sets it. */
    var videoStatsValues = LongArray(0)
    var videoStatsCalls = 0
    var droppedEventsCount = 0L
    var droppedEventsCalls = 0

    /** What the audio pulls answer: no track, no image, no audio until a test sets them. */
    var metadataValues: Array<String>? = null
    var coverValue: ByteArray? = null
    var audioStatsValues = LongArray(0)
    var metadataCalls = 0
    var coverCalls = 0
    var audioStatsCalls = 0

    override fun load(): Boolean = loads

    override fun create(
        name: String,
        deviceId: String,
        filesDir: String,
        accessMode: Int,
        maxW: Int,
        maxH: Int,
        maxFps: Int,
        flags: Int,
    ): Long {
        calls += "create($name,$deviceId,$accessMode,$maxW,$maxH,$maxFps,$flags)"
        return createResult
    }

    override fun start(
        handle: Long,
        listener: NativeListener,
    ): Int {
        calls += "start($handle)"
        this.listener = listener
        return startResult
    }

    override fun stop(handle: Long) {
        calls += "stop($handle)"
    }

    override fun destroy(handle: Long) {
        calls += "destroy($handle)"
    }

    override fun setSurface(
        handle: Long,
        surface: Surface?,
    ) {
        calls += "setSurface($handle,${surface != null})"
        surfaces += surface
    }

    override fun mdnsResult(
        handle: Long,
        token: Int,
        ok: Boolean,
    ) {
        mdnsResults += token to ok
    }

    override fun decide(
        handle: Long,
        requestId: Int,
        admit: Boolean,
    ): Int {
        calls += "decide($requestId,$admit)"
        return 0
    }

    override fun version(): String = versionText

    override fun disconnect(
        handle: Long,
        session: Int,
    ): Int {
        calls += "disconnect($session)"
        return 0
    }

    override fun setMuted(
        handle: Long,
        muted: Boolean,
    ): Int {
        calls += "setMuted($muted)"
        return 0
    }

    override fun setAvOffset(
        handle: Long,
        offsetMs: Int,
    ): Int {
        calls += "setAvOffset($offsetMs)"
        return 0
    }

    override fun reconfigure(
        handle: Long,
        name: String,
        accessMode: Int,
        maxW: Int,
        maxH: Int,
        maxFps: Int,
        flags: Int,
        pairExpiryDays: Int,
        avOffsetMs: Int,
    ): Int {
        calls += "reconfigure($name,$accessMode,$maxW,$maxH,$maxFps,$flags,$pairExpiryDays,$avOffsetMs)"
        return 0
    }

    override fun listPaired(handle: Long): Array<String> = paired

    override fun removePaired(
        handle: Long,
        deviceId: String,
    ): Int {
        calls += "removePaired($deviceId)"
        return 0
    }

    override fun setBlocked(
        handle: Long,
        deviceId: String,
        blocked: Boolean,
    ): Int {
        calls += "setBlocked($deviceId,$blocked)"
        return 0
    }

    override fun capabilities(): Int = capabilityBits

    override fun videoStats(handle: Long): LongArray {
        videoStatsCalls++
        return videoStatsValues.copyOf()
    }

    override fun droppedEvents(handle: Long): Long {
        droppedEventsCalls++
        return droppedEventsCount
    }

    override fun audioMetadata(handle: Long): Array<String>? {
        metadataCalls++
        return metadataValues?.copyOf()
    }

    override fun coverArt(handle: Long): ByteArray? {
        coverCalls++
        return coverValue?.copyOf()
    }

    override fun audioStats(handle: Long): LongArray {
        audioStatsCalls++
        return audioStatsValues.copyOf()
    }

    override fun pinCancel(handle: Long): Int {
        calls += "pinCancel($handle)"
        return NativeConstants.AC_OK
    }
}

/** An [MdnsAdvertiser] that records registrations; tests answer them with [complete]. */
class FakeAdvertiser : MdnsAdvertiser {
    val registered = LinkedHashMap<Int, Pair<String, (Boolean) -> Unit>>()
    val unregistered = mutableListOf<Int>()
    var unregisterAllCount = 0

    override fun register(
        token: Int,
        name: String,
        regtype: String,
        port: Int,
        txt: ByteArray,
        onResult: (Boolean) -> Unit,
    ) {
        registered[token] = "$regtype:$name:$port" to onResult
    }

    override fun unregister(token: Int) {
        unregistered += token
    }

    override fun unregisterAll() {
        unregisterAllCount++
    }

    fun complete(
        token: Int,
        ok: Boolean,
    ) = requireNotNull(registered[token]).second(ok)
}

class FakeEnvironment(
    var address: String? = "192.0.2.20",
) : EngineEnvironment {
    override val appVersion = "0.1.0-test"

    override fun address(): String? = address

    override fun multicastLockHeld() = true

    override fun overlayAllowed() = false
}

/** A [ReceiverEngine] whose state and events the tests drive, recording what the platform asks of it. */
class FakeEngine :
    ReceiverEngine,
    VideoOutput {
    val mutableState = MutableStateFlow<ReceiverState>(ReceiverState.Idle("Test", null))
    val mutableEvents = MutableSharedFlow<EngineEvent>(extraBufferCapacity = 16)
    val started = mutableListOf<ReceiverConfig>()
    val applied = mutableListOf<ReceiverConfig>()
    var stops = 0
    val surfaces = mutableListOf<Surface?>()

    override val state = mutableState
    override val events = mutableEvents
    override val stats = MutableStateFlow<StreamStats?>(null)
    override val capabilities: Set<Capability> = Capability.entries.toSet()

    override suspend fun start(config: ReceiverConfig) {
        started += config
    }

    override fun stop() {
        stops++
    }

    override fun apply(config: ReceiverConfig) {
        applied += config
    }

    override fun decide(
        requestId: Int,
        admit: Boolean,
    ) = Unit

    override fun disconnect() = Unit

    override fun setMuted(muted: Boolean) = Unit

    override fun setAvOffsetMs(offsetMs: Int) = Unit

    override suspend fun pairedDevices(): List<PairedDevice> = emptyList()

    override fun removeDevice(id: DeviceId) = Unit

    override fun setBlocked(
        id: DeviceId,
        blocked: Boolean,
    ) = Unit

    override fun diagnostics(): Diagnostics = error("not used")

    override fun setSurface(surface: Surface?) {
        surfaces += surface
    }
}

/** The repository root (set by Gradle), for the tests that read the frozen headers and config files. */
fun repoFile(path: String): java.io.File =
    java.io.File(requireNotNull(System.getProperty("aircast.repoRoot")) { "aircast.repoRoot unset" }, path)
