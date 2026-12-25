package fr.lunacreatoris.moonie.aircast.engine

import android.util.Log
import android.view.Surface
import fr.lunacreatoris.moonie.aircast.core.AudioCodec
import fr.lunacreatoris.moonie.aircast.core.AudioMetadata
import fr.lunacreatoris.moonie.aircast.core.AudioStats
import fr.lunacreatoris.moonie.aircast.core.Capability
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.Diagnostics
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import fr.lunacreatoris.moonie.aircast.core.EventType
import fr.lunacreatoris.moonie.aircast.core.PairedDevice
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverEngine
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.RejectReason
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.StreamStats
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.VideoStats
import fr.lunacreatoris.moonie.aircast.core.ui.AudioProgress
import fr.lunacreatoris.moonie.aircast.mdns.MdnsAdvertiser
import fr.lunacreatoris.moonie.aircast.nativebridge.NativeApi
import fr.lunacreatoris.moonie.aircast.nativebridge.NativeConstants
import fr.lunacreatoris.moonie.aircast.nativebridge.NativeListener
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.channels.BufferOverflow
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow

/**
 * [ReceiverEngine] over the native engine (libaircast.so, through [NativeApi]).
 *
 * Every native call runs on one engine thread ([EngineThread]). Native callbacks arrive on native threads: they
 * turn events into states at once (under a lock) and post anything that calls back into the engine, so that
 * nativeStop and nativeDestroy are never called from inside a callback.
 *
 * Audio-only streams (AirPlay music) become [ReceiverState.AudioOnly] with their track, cover, progress and
 * pause; audio beside mirroring leaves [ReceiverState.Mirroring] as it is and adds the audio figures to the stats.
 */
class RealEngine(
    private val native: NativeApi,
    private val filesDir: String,
    private val advertiser: MdnsAdvertiser,
    private val environment: EngineEnvironment,
    private val thread: EngineThread = ExecutorEngineThread(),
) : ReceiverEngine,
    VideoOutput,
    StreamCounter,
    ScreenUnderPrompt {
    private val lock = Any()
    private val surfaceLock = Any()

    private val mutableState = MutableStateFlow<ReceiverState>(ReceiverState.Idle(ReceiverSettings.DEFAULT_NAME, null))
    private val mutableEvents =
        MutableSharedFlow<EngineEvent>(extraBufferCapacity = EVENT_BUFFER, onBufferOverflow = BufferOverflow.DROP_OLDEST)
    private val mutableStats = MutableStateFlow<StreamStats?>(null)
    private val mutableStreams = MutableStateFlow(0L)
    private val mutableUnder = MutableStateFlow(mutableState.value)

    override val state: StateFlow<ReceiverState> = mutableState.asStateFlow()
    override val events: SharedFlow<EngineEvent> = mutableEvents.asSharedFlow()

    /**
     * The stream's figures, read about once a second on the engine thread while a client mirrors (video, and audio
     * when it plays beside) or plays audio only (audio); null otherwise.
     */
    override val stats: StateFlow<StreamStats?> = mutableStats.asStateFlow()

    /** See [StreamCounter]: written under lock, by [streamOn], before the state it goes with is published. */
    override val streams: StateFlow<Long> = mutableStreams.asStateFlow()

    /** See [ScreenUnderPrompt]: written under lock, by [publish], before the state it goes with. */
    override val under: StateFlow<ReceiverState> = mutableUnder.asStateFlow()

    override val capabilities: Set<Capability> by lazy {
        if (native.load()) Capability.fromBits(native.capabilities()) else emptySet()
    }

    // Written on the engine thread only; read anywhere.
    @Volatile private var handle = 0L

    @Volatile private var running = false

    // Guarded by lock.
    private var config: ReceiverConfig? = null
    private val clients = HashMap<Int, ClientInfo>()
    private var currentSession = NativeConstants.AC_SESSION_NONE
    private var mdnsRegistered = false
    private var pinCountdown: Cancellable? = null
    private var statsPoll: Cancellable? = null
    private var statsGeneration = 0

    /*
     * The published state is two layers: [screen] is what the receiver plays or shows on its own (Idle, Mirroring,
     * ConnectionLost, Error), and [prompt] is a question for a client that arrives on top of it (AskPending,
     * PinShown, PinBraked). A prompt never replaces the stream under it: when it ends, the screen shows again.
     * Both guarded by lock; [publish] writes the visible one.
     */
    private var screen: ReceiverState = mutableState.value
    private var prompt: ReceiverState? = null

    /** The client asking (Ask) while another one mirrors on the same session: kept apart until admitted. */
    private var pendingClient: Pair<Int, ClientInfo>? = null

    /** The session the [screen]'s stream plays on, or AC_SESSION_NONE. */
    private var streamSession = NativeConstants.AC_SESSION_NONE

    // Guarded by surfaceLock.
    private var surface: Surface? = null

    // The track of the audio session, kept apart from the screen: the client may send it before the audio starts.
    // Guarded by lock.
    private var audioMetadata: AudioMetadata? = null
    private var audioCover: ByteArray? = null
    private var audioProgress: AudioProgress? = null
    private var audioPaused = false

    private val nativeVersion: String? by lazy {
        if (native.load()) runCatching { native.version() }.getOrNull() else null
    }

    /** The listener handed to nativeStart. */
    internal val listener: NativeListener =
        object : NativeListener {
            override fun onEvent(
                type: Int,
                session: Int,
                i0: Int,
                i1: Int,
                s0: String,
                s1: String,
            ) = handle(NativeEvent(type, session, i0, i1, s0, s1))

            override fun mdnsRegister(
                token: Int,
                name: String,
                regtype: String,
                port: Int,
                txt: ByteArray,
            ) {
                advertiser.register(token, name, regtype, port, txt) { ok ->
                    thread.post { if (handle != 0L) native.mdnsResult(handle, token, ok) }
                }
            }

            override fun mdnsUnregister(token: Int) = advertiser.unregister(token)
        }

    // ---- ReceiverEngine ---------------------------------------------------------------------------------------

    override suspend fun start(config: ReceiverConfig) {
        val done = CompletableDeferred<Unit>()
        thread.post {
            try {
                doStart(config)
            } catch (e: RuntimeException) {
                Log.e(TAG, "start failed", e)
                fail(NativeConstants.AC_ERR_STATE)
            } finally {
                done.complete(Unit)
            }
        }
        done.await()
    }

    override fun stop() {
        thread.post { doStop() }
    }

    /** Stops the engine, frees it and ends the engine thread. The engine cannot be used afterwards. */
    fun close() {
        thread.post {
            doStop()
            synchronized(surfaceLock) {
                if (handle != 0L) native.destroy(handle)
                handle = 0L
            }
            thread.shutdown()
        }
    }

    override fun apply(config: ReceiverConfig) {
        thread.post {
            val changed =
                synchronized(lock) {
                    // The settings screens and the service may both apply one change: the second is a no-op.
                    if (this.config == config) return@synchronized false
                    this.config = config
                    val now = screen
                    if (now is ReceiverState.Idle) {
                        screen = now.copy(name = config.name)
                        publish()
                    }
                    true
                }
            if (changed && handle != 0L) checkResult("reconfigure", reconfigure(config))
        }
    }

    override fun decide(
        requestId: Int,
        admit: Boolean,
    ) {
        synchronized(lock) {
            val now = prompt
            if (now is ReceiverState.AskPending && now.requestId == requestId) {
                // An admitted newcomer takes over the session: its name is the one the next stream shows.
                if (admit) pendingClient?.let { (session, client) -> clients[session] = client }
                endPrompt()
            }
        }
        thread.post { if (running) checkResult("decide", native.decide(handle, requestId, admit)) }
    }

    override fun disconnect() {
        // A cancelled PIN or a closed brake card leaves at once; the engine drops the client and confirms later.
        // Cancel on a code also tells the native engine the user refused it (ac_pin_cancel): the code stops pairing
        // at once, whether a stream runs or not. Over a running stream (a mirror or AirPlay music),
        // Cancel only ends the newcomer's prompt: the session number is the streaming client's, so disconnecting it
        // would end the stream that still plays. With no stream, the client waiting at the prompt is dropped too.
        var cancelsPin = false
        val endsStream =
            synchronized(lock) {
                val now = prompt
                val overStream = streamOnScreen()
                if (now is ReceiverState.PinShown || now is ReceiverState.PinBraked) {
                    cancelsPin = now is ReceiverState.PinShown
                    endPrompt()
                    !overStream
                } else {
                    true
                }
            }
        if (!cancelsPin && !endsStream) return
        thread.post {
            if (running) {
                if (cancelsPin) checkResult("pinCancel", native.pinCancel(handle))
                if (endsStream) {
                    val session = synchronized(lock) { currentSession }
                    checkResult("disconnect", native.disconnect(handle, session))
                }
            }
        }
    }

    override fun setMuted(muted: Boolean) {
        // The native engine mutes the audio in its gain stage.
        thread.post { if (running) checkResult("setMuted", native.setMuted(handle, muted)) }
    }

    override fun setAvOffsetMs(offsetMs: Int) {
        val clamped = offsetMs.coerceIn(ReceiverSettings.AV_OFFSET_RANGE_MS)
        thread.post { if (handle != 0L) checkResult("setAvOffset", native.setAvOffset(handle, clamped)) }
    }

    override suspend fun pairedDevices(): List<PairedDevice> {
        val result = CompletableDeferred<List<PairedDevice>>()
        thread.post {
            result.complete(
                try {
                    if (handle != 0L) parsePaired(native.listPaired(handle)) else emptyList()
                } catch (e: RuntimeException) {
                    Log.e(TAG, "listing paired devices failed", e)
                    emptyList()
                },
            )
        }
        return result.await()
    }

    override fun removeDevice(id: DeviceId) {
        thread.post { if (handle != 0L) checkResult("removePaired", native.removePaired(handle, id.value)) }
    }

    override fun setBlocked(
        id: DeviceId,
        blocked: Boolean,
    ) {
        thread.post { if (handle != 0L) checkResult("setBlocked", native.setBlocked(handle, id.value, blocked)) }
    }

    override fun diagnostics(): Diagnostics {
        // Read under surfaceLock, like setSurface: close() frees the native engine under the same lock.
        val dropped =
            synchronized(surfaceLock) {
                if (handle != 0L) native.droppedEvents(handle) else 0L
            }
        return synchronized(lock) {
            Diagnostics(
                appVersion = environment.appVersion,
                nativeVersion = nativeVersion ?: "not loaded",
                deviceId = config?.deviceId ?: DeviceId(""),
                address = environment.address(),
                mdnsRegistered = mdnsRegistered,
                multicastLockHeld = environment.multicastLockHeld(),
                overlayPermission = environment.overlayAllowed(),
                capabilities = capabilities,
                droppedEvents = dropped,
            )
        }
    }

    // ---- VideoOutput ------------------------------------------------------------------------------------------

    override fun setSurface(surface: Surface?) {
        synchronized(surfaceLock) {
            this.surface = surface
            if (handle != 0L) native.setSurface(handle, surface)
        }
    }

    // ---- Engine thread ----------------------------------------------------------------------------------------

    private fun doStart(config: ReceiverConfig) {
        synchronized(lock) { this.config = config }
        if (!native.load()) {
            Log.e(TAG, "the native engine is not available")
            fail(NativeConstants.AC_ERR_UNSUPPORTED)
            return
        }
        if (running) {
            checkResult("reconfigure", reconfigure(config))
            return
        }
        if (handle == 0L) {
            val created =
                native.create(
                    config.name,
                    config.deviceId.value,
                    filesDir,
                    config.access.nativeValue,
                    config.maxWidth,
                    config.maxHeight,
                    config.maxFps,
                    flags(config),
                )
            if (created == 0L) {
                Log.e(TAG, "nativeCreate refused the configuration")
                fail(NativeConstants.AC_ERR_INVALID)
                return
            }
            synchronized(surfaceLock) {
                handle = created
                surface?.let { native.setSurface(created, it) }
            }
            // nativeCreate takes neither the pairing expiry nor the A/V offset: pass them when they are not the defaults.
            if (pairDays(config) != DEFAULT_PAIR_DAYS || config.avOffsetMs != 0) checkResult("reconfigure", reconfigure(config))
        }
        val rc = native.start(handle, listener)
        if (rc != NativeConstants.AC_OK) {
            Log.e(TAG, "nativeStart failed: $rc")
            fail(rc)
            return
        }
        running = true
        synchronized(lock) { idle() }
        Log.i(TAG, "engine started as ${config.name}")
    }

    private fun doStop() {
        if (running) {
            native.stop(handle)
            running = false
        }
        advertiser.unregisterAll()
        synchronized(lock) {
            stopCountdown()
            stopStats()
            clients.clear()
            currentSession = NativeConstants.AC_SESSION_NONE
            mdnsRegistered = false
            audioMetadata = null
            audioCover = null
            audioProgress = null
            audioPaused = false
            if (screen !is ReceiverState.Error) idle()
        }
    }

    private fun reconfigure(config: ReceiverConfig): Int =
        native.reconfigure(
            handle,
            config.name,
            config.access.nativeValue,
            config.maxWidth,
            config.maxHeight,
            config.maxFps,
            flags(config),
            pairDays(config),
            config.avOffsetMs,
        )

    private fun checkResult(
        what: String,
        rc: Int,
    ) {
        if (rc != NativeConstants.AC_OK) Log.w(TAG, "$what returned $rc")
    }

    // ---- Events (native threads) ------------------------------------------------------------------------------

    /** Applies one native event to the state and the event stream. */
    internal fun handle(event: NativeEvent) {
        synchronized(lock) {
            when (event.type) {
                EventType.STARTED -> {
                    idle()
                    emit(EngineEvent.Started(event.i0))
                }

                EventType.MDNS_REGISTERED -> {
                    mdnsRegistered = true
                    emit(EngineEvent.MdnsRegistered(event.s0, event.s1))
                }

                EventType.MDNS_FAILED -> {
                    emit(EngineEvent.MdnsFailed(event.s0, event.i0))
                }

                EventType.CLIENT_CONNECTED -> {
                    val client = ClientInfo(event.s0, event.s1, clients[event.session]?.deviceId)
                    clients[event.session] = client
                    currentSession = event.session
                    if (screen is ReceiverState.ConnectionLost) {
                        screen = idleState()
                        publish()
                    }
                    emit(EngineEvent.ClientConnected(client))
                }

                EventType.ADMIT_REQUEST -> {
                    val timeoutMs = if (event.i1 > 0) event.i1 else ReceiverState.DEFAULT_ASK_TIMEOUT_MS
                    val client: ClientInfo
                    if (isStreaming(event.session)) {
                        // A newcomer asks on the streaming session's number: the stream keeps its own client.
                        client = ClientInfo(event.s0, "", null).withDeviceId(event.s1)
                        pendingClient = event.session to client
                    } else {
                        client = clientOf(event.session, event.s0).withDeviceId(event.s1)
                        clients[event.session] = client
                        pendingClient = null
                    }
                    showPrompt(ReceiverState.AskPending(event.i0, client, timeoutMs))
                }

                EventType.PIN_SHOWN -> {
                    val client =
                        if (isStreaming(event.session)) ClientInfo(event.s0, "", null) else clientOf(event.session, event.s0)
                    showPrompt(ReceiverState.PinShown(event.pin, client, PIN_LIFETIME_S, event.i1))
                    startCountdown(event.pin)
                }

                EventType.PIN_CLEARED -> {
                    if (prompt is ReceiverState.PinShown) endPrompt() else stopCountdown()
                }

                EventType.CLIENT_PAIRED -> {
                    val client = clientOf(event.session, event.s0).withDeviceId(event.s1)
                    clients[event.session] = client
                    emit(EngineEvent.ClientPaired(client))
                }

                EventType.CLIENT_REJECTED -> {
                    val client = clientOf(event.session, event.s0).withDeviceId(event.s1)
                    val reason = RejectReason.fromCode(event.i0) ?: RejectReason.DENIED
                    when (mutableState.value) {
                        is ReceiverState.AskPending -> {
                            endPrompt()
                        }

                        // The native PIN brake (ac_pin AC_PIN_BRAKED): WRONG_PIN with i1 = 1. One wrong code that does
                        // not brake (i1 = 0) shows nothing: its PIN_CLEARED already took the code away, and the next
                        // request shows a new code with the wrong-code warning (PIN_SHOWN.i1).
                        is ReceiverState.Idle, is ReceiverState.PinBraked -> {
                            if (reason == RejectReason.WRONG_PIN && event.i1 == REJECT_BRAKED) {
                                stopCountdown()
                                showPrompt(ReceiverState.PinBraked(client, environment.address()))
                            }
                        }

                        else -> {
                            Unit
                        }
                    }
                    emit(EngineEvent.ClientRejected(client, reason))
                }

                EventType.VIDEO_CONFIGURED -> {
                    // A stream that starts ends a braked PIN prompt; a code on screen and a pending question stay
                    // up (only PIN_CLEARED or Cancel ends a code), and so does the brake over the streaming client's
                    // own new picture (a resolution change).
                    endBrakeFor(event.session)
                    val codec = VideoCodec.entries.firstOrNull { it.nativeValue == event.i0 } ?: VideoCodec.H264
                    screen = ReceiverState.Mirroring(clientOf(event.session, null), codec, event.width, event.height)
                    streamOn(event.session)
                    publish()
                    startStats()
                }

                EventType.VIDEO_STARTED -> {
                    emit(EngineEvent.VideoStarted)
                }

                EventType.VIDEO_STOPPED -> {
                    val reason = StopReason.fromCode(event.i0) ?: StopReason.VIDEO_RESET
                    when (val now = screen) {
                        is ReceiverState.Mirroring -> {
                            stopStats()
                            streamSession = NativeConstants.AC_SESSION_NONE
                            screen = if (reason in LOSS_REASONS) ReceiverState.ConnectionLost(now.client, reason) else idleState()
                            publish()
                        }

                        else -> {
                            Unit
                        }
                    }
                    emit(EngineEvent.VideoStopped(reason))
                }

                EventType.CONN_CLOSED -> {
                    clients.remove(event.session)
                    if (currentSession == event.session) currentSession = NativeConstants.AC_SESSION_NONE
                    val streamGone = screen is ReceiverState.Mirroring
                    if (prompt is ReceiverState.PinShown) {
                        // The native engine keeps a code on screen when the last connection closes (a Mac sends
                        // the typed code on a new one): it goes when used, expired or cleared, never here. Only
                        // the stream under it ends, as it would with no prompt.
                        if (streamGone) idleUnder()
                    } else if (prompt != null || streamGone) {
                        idle()
                    }
                    emit(EngineEvent.ConnectionClosed(event.session))
                }

                EventType.ERROR -> {
                    Log.w(TAG, "native error ${event.i0}: ${event.s0}")
                    emit(EngineEvent.Failure(event.i0, event.s0))
                }

                EventType.AUDIO_STARTED -> {
                    val withVideo = event.i1 == 1
                    val codec = AudioCodec.fromNative(event.i0)
                    val videoPlays = screen is ReceiverState.Mirroring
                    if (!withVideo && !videoPlays) {
                        // A stream that starts ends a braked PIN prompt; a code on screen and a pending question
                        // stay up, and so does the brake shown over the streaming client's own next stream.
                        endBrakeFor(event.session)
                        audioPaused = false
                        screen =
                            ReceiverState.AudioOnly(clientOf(event.session, null), audioMetadata, audioCover, audioProgress, false)
                        streamOn(event.session)
                        publish()
                    }
                    startStats()
                    if (codec != null) emit(EngineEvent.AudioStarted(codec, withVideo)) else Log.w(TAG, "audio codec ${event.i0} unknown")
                }

                EventType.AUDIO_STOPPED -> {
                    val reason = StopReason.fromCode(event.i0) ?: StopReason.VIDEO_RESET
                    audioProgress = null
                    audioPaused = false
                    val now = screen
                    if (now is ReceiverState.AudioOnly) {
                        stopStats()
                        streamSession = NativeConstants.AC_SESSION_NONE
                        screen = if (reason in LOSS_REASONS) ReceiverState.ConnectionLost(now.client, reason) else idleState()
                        publish()
                    }
                    emit(EngineEvent.AudioStopped(reason))
                }

                EventType.AUDIO_PROGRESS -> {
                    audioProgress = AudioProgress(event.i0.toLong().coerceAtLeast(0), event.i1.toLong().coerceAtLeast(0))
                    refreshAudio()
                }

                EventType.AUDIO_PAUSED -> {
                    audioPaused = event.i0 == 1
                    refreshAudio()
                }

                EventType.AUDIO_METADATA -> {
                    // The event carries previews; the full text (and the album) is read right after.
                    audioMetadata = if (event.s0.isEmpty() && event.s1.isEmpty()) null else AudioMetadata(event.s0, event.s1, "")
                    refreshAudio()
                    thread.post { pullMetadata() }
                }

                EventType.COVER_ART -> {
                    if (event.i0 <= 0) {
                        audioCover = null
                        refreshAudio()
                    } else {
                        thread.post { pullCover() }
                    }
                }

                // Unknown types come from a newer library.
                null -> {
                    Log.d(TAG, "event ${event.code} ignored")
                }
            }
        }
    }

    // ---- Helpers (under lock) ---------------------------------------------------------------------------------

    private fun idleState(): ReceiverState = ReceiverState.Idle(config?.name ?: ReceiverSettings.DEFAULT_NAME, environment.address())

    /** Back to Idle: no prompt, no stream. */
    private fun idle() {
        stopCountdown()
        prompt = null
        idleUnder()
    }

    /** No stream: Idle under the prompt, which stays as it is (its countdown included). */
    private fun idleUnder() {
        stopStats()
        pendingClient = null
        streamSession = NativeConstants.AC_SESSION_NONE
        screen = idleState()
        publish()
    }

    /**
     * The screen's stream plays on [session]: a new stream session (see [StreamCounter]) unless that session was
     * already streaming. Call before the state is published.
     */
    private fun streamOn(session: Int) {
        if (streamSession == NativeConstants.AC_SESSION_NONE || streamSession != session) mutableStreams.value++
        streamSession = session
    }

    /** The engine failed: Error shows, with nothing on top of it. */
    private fun fail(code: Int) {
        synchronized(lock) {
            stopCountdown()
            stopStats()
            prompt = null
            pendingClient = null
            streamSession = NativeConstants.AC_SESSION_NONE
            screen = ReceiverState.Error(code)
            publish()
        }
    }

    /** Puts [question] on top of the screen; a stream under it keeps playing. */
    private fun showPrompt(question: ReceiverState) {
        prompt = question
        publish()
    }

    /** Ends the prompt: the screen under it (a running stream included) shows again. */
    private fun endPrompt() {
        stopCountdown()
        prompt = null
        pendingClient = null
        publish()
    }

    private fun publish() {
        mutableUnder.value = screen
        mutableState.value = prompt ?: screen
    }

    /** Puts the audio session's track, cover, progress and pause on an audio-only screen. */
    private fun refreshAudio() {
        val now = screen as? ReceiverState.AudioOnly ?: return
        screen = ReceiverState.AudioOnly(now.client, audioMetadata, audioCover, audioProgress, audioPaused)
        publish()
    }

    /** Engine thread: reads the track's full text (the event only carries previews). */
    private fun pullMetadata() {
        val fields =
            try {
                if (running && handle != 0L) native.audioMetadata(handle) else null
            } catch (e: RuntimeException) {
                Log.w(TAG, "reading the track failed", e)
                return
            }
        synchronized(lock) {
            audioMetadata =
                fields?.takeIf { it.size >= NativeConstants.METADATA_COUNT }?.let {
                    AudioMetadata(
                        it[NativeConstants.METADATA_TITLE],
                        it[NativeConstants.METADATA_ARTIST],
                        it[NativeConstants.METADATA_ALBUM],
                    )
                }
            refreshAudio()
        }
    }

    /** Engine thread: reads the cover image the client sent. */
    private fun pullCover() {
        val image =
            try {
                if (running && handle != 0L) native.coverArt(handle) else null
            } catch (e: RuntimeException) {
                Log.w(TAG, "reading the cover failed", e)
                return
            }
        synchronized(lock) {
            audioCover = image?.takeIf { it.isNotEmpty() }
            refreshAudio()
        }
    }

    /**
     * A stream that starts on [session] ends a braked PIN prompt (no code is shown, and the native engine sends
     * nothing when the brake ends): the client streaming is admitted. It never ends a code on screen: the native
     * engine sends PIN_CLEARED, ahead of the stream, when the code is used (ac_pin_paired), expires or the access
     * mode changes, and a client already paired streams without the code, which stays valid for the one that asked
     * for it. A pending question stays up, and so does the brake when [session] is the streaming one: the native
     * engine gives an admitted newcomer a new session (after CONN_CLOSED of the old one), so a stream event on the
     * streaming session is never the newcomer's.
     */
    private fun endBrakeFor(session: Int) {
        if (prompt !is ReceiverState.PinBraked) return
        if (streamSession != NativeConstants.AC_SESSION_NONE && streamSession == session) return
        stopCountdown()
        prompt = null
    }

    /** Whether a stream plays on [session] (see [streamOnScreen]). */
    private fun isStreaming(session: Int): Boolean = streamOnScreen() && streamSession == session

    /** Whether the screen holds a running stream: a mirror or AirPlay music. */
    private fun streamOnScreen(): Boolean {
        val now = screen
        return now is ReceiverState.Mirroring || now is ReceiverState.AudioOnly
    }

    private fun clientOf(
        session: Int,
        name: String?,
    ): ClientInfo {
        val known = clients[session]
        return when {
            known != null && (name.isNullOrEmpty() || name == known.name) -> known
            known != null -> known.copy(name = name ?: known.name)
            else -> ClientInfo(name.orEmpty(), "", null)
        }
    }

    private fun ClientInfo.withDeviceId(id: String): ClientInfo = if (id.isEmpty()) this else copy(deviceId = DeviceId(id))

    private fun emit(event: EngineEvent) {
        mutableEvents.tryEmit(event)
    }

    private fun startCountdown(pin: String) {
        stopCountdown()
        pinCountdown = thread.postDelayed(1000L) { tick(pin) }
    }

    private fun tick(pin: String) {
        synchronized(lock) {
            val now = prompt
            if (now !is ReceiverState.PinShown || now.pin != pin) return
            val left = (now.secondsLeft - 1).coerceAtLeast(0)
            prompt = now.copy(secondsLeft = left)
            publish()
            pinCountdown =
                if (left > 0) {
                    thread.postDelayed(1000L) { tick(pin) }
                } else {
                    thread.postDelayed(PIN_EXPIRY_GRACE_MS) { expire(pin) }
                }
        }
    }

    /*
     * The countdown reached 0 a grace ago and the native PIN_CLEARED never came: the code is past its lifetime, so
     * the prompt goes and the screen under it shows again. No native call: the native engine owns the code, and a
     * late cancel could take away a new code it has shown in the meantime.
     */
    private fun expire(pin: String) {
        synchronized(lock) {
            val now = prompt
            if (now !is ReceiverState.PinShown || now.pin != pin) return
            pinCountdown = null
            endPrompt()
        }
    }

    private fun stopCountdown() {
        pinCountdown?.cancel()
        pinCountdown = null
    }

    /** Starts reading the video stats, unless a poll already runs for this stream. */
    private fun startStats() {
        if (statsPoll != null) return
        val generation = ++statsGeneration
        statsPoll = thread.postDelayed(0L) { pollStats(generation) }
    }

    private fun stopStats() {
        statsGeneration++
        statsPoll?.cancel()
        statsPoll = null
        mutableStats.value = null
    }

    /** Engine thread: reads the stats once, publishes them and schedules the next read. */
    private fun pollStats(generation: Int) {
        val audioOnly = synchronized(lock) { screen is ReceiverState.AudioOnly }
        val values =
            try {
                if (running && handle != 0L && !audioOnly) native.videoStats(handle) else null
            } catch (e: RuntimeException) {
                Log.w(TAG, "reading the video stats failed", e)
                null
            }
        val audioValues =
            try {
                if (running && handle != 0L) native.audioStats(handle) else null
            } catch (e: RuntimeException) {
                Log.w(TAG, "reading the audio stats failed", e)
                null
            }
        synchronized(lock) {
            // The stream under any prompt: a question for a newcomer does not stop the running stream's stats.
            val now = screen
            // A poll that was stopped (or replaced) while it read the stats publishes nothing.
            if (generation != statsGeneration) return
            val audio = audioValues?.let { audioStatsOf(it) }
            mutableStats.value =
                when (now) {
                    is ReceiverState.Mirroring -> {
                        StreamStats(video = values?.let { videoStatsOf(it, now) }, audio = audio)
                    }

                    is ReceiverState.AudioOnly -> {
                        StreamStats(video = null, audio = audio)
                    }

                    else -> {
                        stopStats() // the stream ended through a state that does not go through idle()
                        return
                    }
                }
            statsPoll = thread.postDelayed(STATS_PERIOD_MS) { pollStats(generation) }
        }
    }

    companion object {
        /** CLIENT_REJECTED.i1 for WRONG_PIN when pairing is braked (events.h). */
        private const val REJECT_BRAKED = 1

        private const val TAG = "AircastEngine"
        private const val EVENT_BUFFER = 64

        /** How often the video stats are read while mirroring. */
        const val STATS_PERIOD_MS = 1000L

        /** AC_PIN_LIFETIME_MS of native/src/core/ac_pin.h, in seconds: how long a PIN stays on screen. */
        const val PIN_LIFETIME_S = 60

        /** How long a code whose countdown reached 0 stays up waiting for the native PIN_CLEARED before the app ends it. */
        const val PIN_EXPIRY_GRACE_MS = 2000L

        /** The native default pairing expiry (jni_bridge.c DEFAULT_PAIR_EXPIRY_DAYS). */
        const val DEFAULT_PAIR_DAYS = 30

        /** Stop reasons where the stream ended without the client saying so: the screen shows "connection lost". */
        val LOSS_REASONS: Set<StopReason> =
            setOf(StopReason.VIDEO_RESET, StopReason.CONN_DESTROY, StopReason.CONN_RESET, StopReason.WATCHDOG)

        fun flags(config: ReceiverConfig): Int = NativeConstants.flags(config.hevc, config.takeover)

        /** ac_config.pair_expiry_days: 0 for never. */
        fun pairDays(config: ReceiverConfig): Int = config.pairing.days ?: 0

        /**
         * nativeVideoStats' values into [VideoStats], or null when the array is short (no engine). A codec, width or
         * height of 0 (the sink not configured yet) falls back to what the stream announced in [stream].
         */
        fun videoStatsOf(
            values: LongArray,
            stream: ReceiverState.Mirroring,
        ): VideoStats? {
            if (values.size < NativeConstants.VIDEO_STATS_COUNT) return null

            fun int(index: Int): Int = values[index].coerceIn(0L, Int.MAX_VALUE.toLong()).toInt()
            val codec = VideoCodec.entries.firstOrNull { it.nativeValue.toLong() == values[NativeConstants.STAT_CODEC] } ?: stream.codec
            return VideoStats(
                codec = codec,
                width = int(NativeConstants.STAT_WIDTH).takeIf { it > 0 } ?: stream.width,
                height = int(NativeConstants.STAT_HEIGHT).takeIf { it > 0 } ?: stream.height,
                framesPerSecond = values[NativeConstants.STAT_FPS_X100] / 100.0,
                bitrateKbps = int(NativeConstants.STAT_BITRATE_KBPS),
                framesDropped = values[NativeConstants.STAT_FRAMES_DROPPED],
                decodeLatencyMs = values[NativeConstants.STAT_DECODE_LATENCY_US] / 1000.0,
            )
        }

        /** The nerd strip's name of an ac_audio_codec. */
        fun audioCodecName(codec: AudioCodec?): String =
            when (codec) {
                AudioCodec.ALAC -> "ALAC"
                AudioCodec.AAC_LC -> "AAC-LC"
                AudioCodec.AAC_ELD -> "AAC-ELD"
                null -> "audio"
            }

        /** nativeAudioStats' values into [AudioStats], or null when the array is short (no audio plays). */
        fun audioStatsOf(values: LongArray): AudioStats? {
            if (values.size < NativeConstants.AUDIO_STATS_COUNT) return null

            fun int(index: Int): Int = values[index].coerceIn(Int.MIN_VALUE.toLong(), Int.MAX_VALUE.toLong()).toInt()
            return AudioStats(
                codec = audioCodecName(AudioCodec.fromNative(int(NativeConstants.AUDIO_STAT_CODEC))),
                sampleRate = int(NativeConstants.AUDIO_STAT_SAMPLE_RATE).coerceAtLeast(0),
                channels = int(NativeConstants.AUDIO_STAT_CHANNELS).coerceAtLeast(0),
                packetsDropped = values[NativeConstants.AUDIO_STAT_PACKETS_DROPPED],
                avOffsetMs = int(NativeConstants.AUDIO_STAT_AV_OFFSET_MS),
                syncErrorMs = values[NativeConstants.AUDIO_STAT_SYNC_ERROR_US] / 1000.0,
                underruns = values[NativeConstants.AUDIO_STAT_UNDERRUNS],
                latencyMs = values[NativeConstants.AUDIO_STAT_LATENCY_US] / 1000.0,
            )
        }

        /** nativeListPaired's six strings per device into [PairedDevice]s; a short tail is dropped. */
        fun parsePaired(fields: Array<String>): List<PairedDevice> =
            fields.toList().chunked(6).filter { it.size == 6 }.map { f ->
                val expires = f[4].toLongOrNull() ?: 0L
                PairedDevice(
                    id = DeviceId(f[0]),
                    name = f[2],
                    pairedAtEpochS = f[3].toLongOrNull() ?: 0L,
                    expiresAtEpochS = if (expires == 0L) null else expires,
                    blocked = f[5] == "1",
                )
            }
    }
}
