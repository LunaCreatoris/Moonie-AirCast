package fr.lunacreatoris.moonie.aircast.core.fake

import fr.lunacreatoris.moonie.aircast.core.Capability
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.Clock
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.Diagnostics
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import fr.lunacreatoris.moonie.aircast.core.ManualClock
import fr.lunacreatoris.moonie.aircast.core.PairedDevice
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverEngine
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.RejectReason
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.StreamStats
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.ui.AudioProgress
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlin.random.Random

/**
 * A [ReceiverEngine] with no network and no native code, for tests, goldens and UI work before the real engine
 * exists. It starts running in [scenario], records every call in [calls], and moves only when told to (the
 * simulate* functions and [tick]), so it is deterministic: the same scenario, [clock] and [seed] always give the
 * same states.
 *
 * Every capability is on by default; pass a smaller [capabilities] set to mimic a reduced engine.
 */
class FakeEngine(
    val scenario: FakeScenario = FakeScenario.Idle,
    private val clock: Clock = ManualClock(),
    private val seed: Long = DEFAULT_SEED,
    override val capabilities: Set<Capability> = Capability.entries.toSet(),
    private var receiverName: String = FakeFixtures.RECEIVER_NAME,
) : ReceiverEngine {
    /** One call made on the engine, in order. */
    sealed interface Call {
        data class Start(val config: ReceiverConfig) : Call

        data object Stop : Call

        data class Apply(val config: ReceiverConfig) : Call

        data class Decide(val requestId: Int, val admit: Boolean) : Call

        data object Disconnect : Call

        data class SetMuted(val muted: Boolean) : Call

        data class SetAvOffset(val offsetMs: Int) : Call

        data class RemoveDevice(val id: DeviceId) : Call

        data class SetBlocked(val id: DeviceId, val blocked: Boolean) : Call
    }

    private val random = Random(seed)
    private val mutableState = MutableStateFlow(initialState())
    private val mutableEvents = MutableSharedFlow<EngineEvent>(extraBufferCapacity = EVENT_BUFFER)
    private val mutableStats = MutableStateFlow(initialStats())
    private val recorded = mutableListOf<Call>()
    private val devices = initialDevices().toMutableList()
    private var config: ReceiverConfig? = null
    private var avOffsetMs = 0

    override val state: StateFlow<ReceiverState> = mutableState.asStateFlow()
    override val events: SharedFlow<EngineEvent> = mutableEvents.asSharedFlow()
    override val stats: StateFlow<StreamStats?> = mutableStats.asStateFlow()

    /** Whether the engine runs: a scenario starts running; [stop] stops it and [start] starts it again. */
    var running: Boolean = true
        private set

    /** The session's mute, as last set. */
    var muted: Boolean = false
        private set

    /** Every call made so far, oldest first. */
    val calls: List<Call> get() = synchronized(recorded) { recorded.toList() }

    /** The configuration last passed to [start] or [apply], or null before either. */
    val lastConfig: ReceiverConfig? get() = config

    override suspend fun start(config: ReceiverConfig) {
        record(Call.Start(config))
        this.config = config
        receiverName = config.name
        avOffsetMs = config.avOffsetMs.coerceIn(ReceiverSettings.AV_OFFSET_RANGE_MS)
        val wasRunning = running
        running = true
        if (!wasRunning || mutableState.value is ReceiverState.Idle) {
            mutableState.value = ReceiverState.Idle(receiverName, FakeFixtures.ADDRESS)
        }
        mutableEvents.tryEmit(EngineEvent.Started(AIRPLAY_PORT))
    }

    override fun stop() {
        record(Call.Stop)
        if (!running) return
        running = false
        endStream(StopReason.ENGINE_STOPPED)
        mutableState.value = ReceiverState.Idle(receiverName, FakeFixtures.ADDRESS)
    }

    override fun apply(config: ReceiverConfig) {
        record(Call.Apply(config))
        this.config = config
        receiverName = config.name
        avOffsetMs = config.avOffsetMs.coerceIn(ReceiverSettings.AV_OFFSET_RANGE_MS)
        val current = mutableState.value
        if (running && current is ReceiverState.Idle) mutableState.value = current.copy(name = receiverName)
    }

    override fun decide(requestId: Int, admit: Boolean) {
        record(Call.Decide(requestId, admit))
        if (!running) return
        val current = mutableState.value as? ReceiverState.AskPending ?: return
        if (current.requestId != requestId) return
        if (admit) {
            mutableEvents.tryEmit(EngineEvent.ClientConnected(current.client))
            startMirroring(current.client)
        } else {
            mutableEvents.tryEmit(EngineEvent.ClientRejected(current.client, RejectReason.DENIED))
            goIdle()
        }
    }

    override fun disconnect() {
        record(Call.Disconnect)
        if (!running) return
        if (mutableState.value is ReceiverState.Idle || mutableState.value is ReceiverState.Error) return
        endStream(StopReason.LOCAL_DISCONNECT)
        goIdle()
    }

    override fun setMuted(muted: Boolean) {
        record(Call.SetMuted(muted))
        if (!running) return
        this.muted = muted
    }

    override fun setAvOffsetMs(offsetMs: Int) {
        record(Call.SetAvOffset(offsetMs))
        if (!running) return
        avOffsetMs = offsetMs.coerceIn(ReceiverSettings.AV_OFFSET_RANGE_MS)
        val current = mutableStats.value ?: return
        mutableStats.value = current.copy(audio = current.audio?.copy(avOffsetMs = avOffsetMs))
    }

    override suspend fun pairedDevices(): List<PairedDevice> = synchronized(devices) { devices.toList() }

    override fun removeDevice(id: DeviceId) {
        record(Call.RemoveDevice(id))
        synchronized(devices) { devices.removeAll { it.id == id } }
    }

    override fun setBlocked(id: DeviceId, blocked: Boolean) {
        record(Call.SetBlocked(id, blocked))
        synchronized(devices) {
            val index = devices.indexOfFirst { it.id == id }
            if (index >= 0) devices[index] = devices[index].copy(blocked = blocked)
        }
    }

    override fun diagnostics(): Diagnostics = Diagnostics(
        appVersion = FakeFixtures.APP_VERSION,
        nativeVersion = FakeFixtures.NATIVE_VERSION,
        deviceId = FakeFixtures.RECEIVER_DEVICE_ID,
        address = FakeFixtures.ADDRESS,
        mdnsRegistered = running,
        multicastLockHeld = running,
        overlayPermission = true,
        capabilities = capabilities,
        droppedEvents = 0,
    )

    /** Moves the PIN countdown by [seconds]; at zero a new PIN is drawn from the seed and the countdown restarts. */
    fun tick(seconds: Int = 1) {
        require(seconds >= 0)
        val current = mutableState.value as? ReceiverState.PinShown ?: return
        val left = current.secondsLeft - seconds
        mutableState.value = if (left > 0) {
            current.copy(secondsLeft = left)
        } else {
            current.copy(pin = nextPin(), secondsLeft = Reducers.PIN_LIFETIME_S)
        }
    }

    /** A new client asks to pair: a fresh PIN shows. */
    fun simulatePairing(client: ClientInfo = FakeFixtures.MAC) {
        if (!running) return
        mutableEvents.tryEmit(EngineEvent.ClientConnected(client))
        mutableState.value = ReceiverState.PinShown(nextPin(), client, Reducers.PIN_LIFETIME_S, wrongTries = 0)
    }

    /**
     * The client typed [pin]. The right one pairs it (kept for the configured pairing time) and starts
     * mirroring; a wrong one counts a try and shows a new PIN.
     */
    fun simulatePinEntry(pin: String) {
        val current = mutableState.value as? ReceiverState.PinShown ?: return
        if (pin == current.pin) {
            pair(current.client)
            mutableEvents.tryEmit(EngineEvent.ClientPaired(current.client))
            startMirroring(current.client)
        } else {
            mutableEvents.tryEmit(EngineEvent.ClientRejected(current.client, RejectReason.WRONG_PIN))
            mutableState.value = current.copy(
                pin = nextPin(),
                secondsLeft = Reducers.PIN_LIFETIME_S,
                wrongTries = current.wrongTries + 1,
            )
        }
    }

    /** Access mode Ask: [client] waits for a yes or no, for [timeoutMs]. */
    fun simulateAccessRequest(
        client: ClientInfo = FakeFixtures.MAC,
        requestId: Int = FakeFixtures.ASK_REQUEST_ID,
        timeoutMs: Int = ReceiverState.DEFAULT_ASK_TIMEOUT_MS,
    ) {
        if (!running) return
        mutableState.value = ReceiverState.AskPending(requestId, client, timeoutMs)
    }

    /** Too many wrong codes: pairing is braked for [client], no code on screen. */
    fun simulatePinBraked(client: ClientInfo = FakeFixtures.MAC) {
        if (!running) return
        mutableEvents.tryEmit(EngineEvent.ClientRejected(client, RejectReason.WRONG_PIN))
        mutableState.value = ReceiverState.PinBraked(client, FakeFixtures.ADDRESS)
    }

    /** The stream drops without the client saying so. */
    fun simulateConnectionLost(reason: StopReason = StopReason.WATCHDOG) {
        val client = currentClient() ?: return
        endStream(reason)
        mutableState.value = ReceiverState.ConnectionLost(client, reason)
    }

    /** The engine fails with native code [code]. */
    fun simulateFailure(code: Int = AC_ERR_NETWORK, message: String = "network unavailable") {
        endStream(StopReason.ENGINE_STOPPED)
        mutableEvents.tryEmit(EngineEvent.Failure(code, message))
        mutableState.value = ReceiverState.Error(code)
    }

    /** Back to waiting, as after a lost connection's timeout. */
    fun simulateBackToIdle() = goIdle()

    /** The audio-only client reports where the track stands. */
    fun simulateAudioProgress(positionMs: Long, durationMs: Long) {
        val current = mutableState.value as? ReceiverState.AudioOnly ?: return
        mutableState.value = audioOnly(current, AudioProgress(positionMs, durationMs), current.paused)
    }

    /** The audio-only client pauses ([paused]) or resumes playback. */
    fun simulateAudioPaused(paused: Boolean) {
        val current = mutableState.value as? ReceiverState.AudioOnly ?: return
        mutableState.value = audioOnly(current, current.progress, paused)
    }

    private fun record(call: Call) {
        synchronized(recorded) { recorded += call }
    }

    private fun nextPin(): String = random.nextInt(0, 10_000).toString().padStart(4, '0')

    private fun pair(client: ClientInfo) {
        val id = client.deviceId ?: return
        val now = clock.nowEpochS()
        val days = config?.pairing?.days ?: ReceiverSettings().pairing.days
        synchronized(devices) {
            devices.removeAll { it.id == id }
            devices += PairedDevice(id, client.name, now, days?.let { now + it * DAY_S }, blocked = false)
        }
    }

    private fun startMirroring(client: ClientInfo) {
        mutableState.value = ReceiverState.Mirroring(client, VideoCodec.H264, 1920, 1080)
        mutableStats.value = FakeFixtures.stats(avOffsetMs)
        mutableEvents.tryEmit(EngineEvent.VideoStarted)
    }

    private fun endStream(reason: StopReason) {
        val now = mutableState.value
        val streaming = now is ReceiverState.Mirroring || now is ReceiverState.AudioOnly
        mutableStats.value = null
        if (streaming) mutableEvents.tryEmit(EngineEvent.VideoStopped(reason))
    }

    private fun audioOnly(from: ReceiverState.AudioOnly, progress: AudioProgress?, paused: Boolean) =
        ReceiverState.AudioOnly(from.client, from.metadata, from.coverArt, progress, paused)

    private fun goIdle() {
        mutableStats.value = null
        mutableState.value = ReceiverState.Idle(receiverName, FakeFixtures.ADDRESS)
    }

    private fun currentClient(): ClientInfo? = when (val s = mutableState.value) {
        is ReceiverState.Mirroring -> s.client
        is ReceiverState.AudioOnly -> s.client
        is ReceiverState.PinShown -> s.client
        is ReceiverState.AskPending -> s.client
        is ReceiverState.PinBraked -> s.client
        is ReceiverState.ConnectionLost -> s.client
        is ReceiverState.Idle, is ReceiverState.Error -> null
    }

    private fun initialState(): ReceiverState = when (scenario) {
        FakeScenario.Idle, FakeScenario.ManyDevices, FakeScenario.EmptyDevices ->
            ReceiverState.Idle(receiverName, FakeFixtures.ADDRESS)
        FakeScenario.Pin ->
            ReceiverState.PinShown(FakeFixtures.PIN, FakeFixtures.MAC, FakeFixtures.PIN_SECONDS_LEFT, wrongTries = 0)
        FakeScenario.WrongPin ->
            ReceiverState.PinShown(nextPin(), FakeFixtures.MAC, Reducers.PIN_LIFETIME_S, wrongTries = 1)
        FakeScenario.Ask -> ReceiverState.AskPending(FakeFixtures.ASK_REQUEST_ID, FakeFixtures.MAC)
        FakeScenario.Mirroring, FakeScenario.Nerd ->
            ReceiverState.Mirroring(FakeFixtures.MAC, VideoCodec.H264, 1920, 1080)
        FakeScenario.AudioCover ->
            ReceiverState.AudioOnly(FakeFixtures.PHONE, FakeFixtures.TRACK, FakeFixtures.coverArtPng())
        FakeScenario.AudioProgress ->
            ReceiverState.AudioOnly(FakeFixtures.PHONE, FakeFixtures.TRACK, FakeFixtures.coverArtPng(), FakeFixtures.TRACK_PROGRESS)
        FakeScenario.AudioPaused ->
            ReceiverState.AudioOnly(
                FakeFixtures.PHONE,
                FakeFixtures.TRACK,
                FakeFixtures.coverArtPng(),
                FakeFixtures.TRACK_PROGRESS,
                paused = true,
            )
        FakeScenario.Lost -> ReceiverState.ConnectionLost(FakeFixtures.MAC, StopReason.WATCHDOG)
        FakeScenario.Error -> ReceiverState.Error(AC_ERR_NETWORK)
    }

    private fun initialStats(): StreamStats? = when (scenario) {
        FakeScenario.Mirroring, FakeScenario.Nerd -> FakeFixtures.stats(avOffsetMs = 0)
        else -> null
    }

    private fun initialDevices(): List<PairedDevice> {
        val now = clock.nowEpochS()
        return when (scenario) {
            FakeScenario.EmptyDevices -> emptyList()
            FakeScenario.ManyDevices -> FakeFixtures.manyPairedDevices(now, seed)
            else -> FakeFixtures.pairedDevices(now)
        }
    }

    companion object {
        /** The seed every scenario uses unless told otherwise. */
        const val DEFAULT_SEED: Long = 20_261_215L

        /** AC_ERR_NETWORK in native/include/aircast/aircast.h. */
        const val AC_ERR_NETWORK: Int = -5

        /** The legacy AirPlay control port (config: fixed TCP 7000). */
        const val AIRPLAY_PORT: Int = 7000

        private const val EVENT_BUFFER = 64
        private const val DAY_S = 86_400L
    }
}
