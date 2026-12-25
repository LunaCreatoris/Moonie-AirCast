package fr.lunacreatoris.moonie.aircast.core.ui

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.ClientName
import fr.lunacreatoris.moonie.aircast.core.Diagnostics
import fr.lunacreatoris.moonie.aircast.core.MaxFps
import fr.lunacreatoris.moonie.aircast.core.PairedDevice
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverName
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.Resolution
import fr.lunacreatoris.moonie.aircast.core.StreamStats

/**
 * Pure reducers: engine state and settings in, one UI state per screen out. No I/O, no clock read, no Android:
 * every input is a parameter, so each screen state is a plain function call in tests.
 */
object Reducers {
    /** How long a PIN stays valid before a new one is shown, in seconds (the countdown bar's full width). */
    const val PIN_LIFETIME_S: Int = 60

    /** Below this frame rate the nerd strip shows the rate in the warning colour. */
    const val SMOOTH_FPS: Double = 50.0

    private const val SECONDS_PER_DAY: Long = 86_400L

    /**
     * The stream layer for [state]. Error keeps Home on screen, with the failure as its status. [update] is a
     * newer published version, shown on Home.
     */
    fun stream(
        state: ReceiverState,
        settings: ReceiverSettings,
        app: AppInfo,
        stats: StreamStats? = null,
        update: String? = null,
    ): StreamUiState = when (state) {
        is ReceiverState.Idle -> StreamUiState.Home(
            HomeUiState(state.name, state.address, settings.access, HomeStatus.Ready, app, update),
        )
        is ReceiverState.Error -> StreamUiState.Home(
            HomeUiState(settings.nameOn(app.tvName), null, settings.access, HomeStatus.Failed(state.code), app, update),
        )
        is ReceiverState.PinShown -> StreamUiState.Pin(
            PinUiState(
                receiverName = settings.nameOn(app.tvName),
                clientName = ClientName.display(state.client.name),
                digits = state.pin.toList(),
                secondsLeft = state.secondsLeft.coerceAtLeast(0),
                remaining = (state.secondsLeft.toFloat() / PIN_LIFETIME_S).coerceIn(0f, 1f),
                wrongTries = state.wrongTries.coerceAtLeast(0),
                pairingDays = settings.pairing.days,
            ),
        )
        is ReceiverState.AskPending -> StreamUiState.Ask(
            AskUiState(
                state.requestId,
                settings.nameOn(app.tvName),
                ClientName.display(state.client.name),
                state.client.model,
                StreamReducers.askTimeoutS(state.timeoutMs),
            ),
        )
        // The braked card shows over Home (StreamReducers.pinBraked).
        is ReceiverState.PinBraked -> StreamUiState.Home(
            HomeUiState(settings.nameOn(app.tvName), state.address, settings.access, HomeStatus.Ready, app, update),
        )
        is ReceiverState.Mirroring -> StreamUiState.Mirroring(
            MirroringUiState(
                clientName = ClientName.display(state.client.name),
                codec = state.codec,
                width = state.width,
                height = state.height,
                nerd = nerdStrip(settings, stats),
            ),
        )
        is ReceiverState.AudioOnly -> StreamUiState.Audio(
            AudioUiState(
                clientName = ClientName.display(state.client.name),
                title = state.metadata?.title?.ifBlank { null },
                artist = state.metadata?.artist?.ifBlank { null },
                album = state.metadata?.album?.ifBlank { null },
                coverArt = state.coverArt?.takeIf { settings.coverArt && it.isNotEmpty() },
                progress = state.progress?.takeIf { it.durationMs > 0 },
                paused = state.paused,
            ),
        )
        is ReceiverState.ConnectionLost -> StreamUiState.Lost(LostUiState(ClientName.display(state.client.name), state.reason))
    }

    /**
     * The nerd strip for the stream in [state]: an audio-only stream's audio figures (no video part, even if a
     * stale one is measured), or the mirroring figures of [nerdStrip].
     */
    fun nerdStrip(settings: ReceiverSettings, stats: StreamStats?, state: ReceiverState): NerdStripUiState? =
        when (state) {
            is ReceiverState.AudioOnly -> nerdStrip(settings, stats?.copy(video = null))
            else -> nerdStrip(settings, stats)
        }

    /** The nerd strip, or null when nerd mode is off or nothing is measured. */
    fun nerdStrip(settings: ReceiverSettings, stats: StreamStats?): NerdStripUiState? {
        if (!settings.nerd || stats == null || (stats.video == null && stats.audio == null)) return null
        return NerdStripUiState(
            video = stats.video?.let {
                NerdStripUiState.NerdVideo(
                    framesPerSecond = it.framesPerSecond,
                    lines = minOf(it.width, it.height),
                    codec = it.codec,
                    bitrateKbps = it.bitrateKbps,
                    framesDropped = it.framesDropped,
                    decodeLatencyMs = it.decodeLatencyMs,
                    smooth = it.framesPerSecond >= SMOOTH_FPS,
                )
            },
            audio = stats.audio?.let {
                NerdStripUiState.NerdAudio(
                    codec = it.codec,
                    sampleRate = it.sampleRate,
                    packetsDropped = it.packetsDropped,
                    avOffsetMs = it.avOffsetMs,
                    syncErrorMs = it.syncErrorMs,
                    underruns = it.underruns,
                )
            },
        )
    }

    /** The quick menu. [muted] is the session's mute, never stored. */
    fun quickMenu(settings: ReceiverSettings, muted: Boolean): QuickMenuUiState {
        val range = ReceiverSettings.AV_OFFSET_RANGE_MS
        val offset = settings.avOffsetMs.coerceIn(range)
        return QuickMenuUiState(
            nerd = settings.nerd,
            muted = muted,
            avOffsetMs = offset,
            canDecreaseAvOffset = offset > range.first,
            canIncreaseAvOffset = offset < range.last,
        )
    }

    /**
     * One settings section. [pairedCount] is the number of paired devices, [address] where clients reach the
     * receiver (null without a network), [update] where the update check stands (About shows a New version row
     * only while a newer version is known).
     */
    fun settings(
        section: SettingsSection,
        settings: ReceiverSettings,
        app: AppInfo,
        pairedCount: Int,
        address: String?,
        update: UpdateStatus = UpdateStatus(),
    ): SettingsUiState {
        val rows = when (section) {
            SettingsSection.Receiver -> listOf(
                SettingRow.Link(SettingId.Name, RowValue.Text(settings.nameOn(app.tvName))),
                accessRow(settings),
                SettingRow.Toggle(SettingId.StartOnBoot, settings.startOnBoot),
                SettingRow.Toggle(SettingId.ShowOnConnect, settings.showOnConnect),
                SettingRow.Toggle(SettingId.Takeover, settings.takeover),
            )
            SettingsSection.Devices -> listOf(
                SettingRow.Link(SettingId.PairedDevices, RowValue.Count(pairedCount.coerceAtLeast(0))),
                pairingRow(settings),
            )
            SettingsSection.Playback -> listOf(
                resolutionRow(settings),
                fpsRow(settings),
                SettingRow.Toggle(SettingId.Hevc, settings.hevc),
                SettingRow.Stepper(
                    SettingId.ScreenBorder,
                    settings.screenBorderPermille.coerceIn(ReceiverSettings.SCREEN_BORDER_RANGE_PERMILLE),
                    ReceiverSettings.SCREEN_BORDER_RANGE_PERMILLE,
                    ReceiverSettings.SCREEN_BORDER_STEP_PERMILLE,
                ),
                SettingRow.Stepper(
                    SettingId.AvSync,
                    settings.avOffsetMs.coerceIn(ReceiverSettings.AV_OFFSET_RANGE_MS),
                    ReceiverSettings.AV_OFFSET_RANGE_MS,
                    ReceiverSettings.AV_OFFSET_STEP_MS,
                ),
                SettingRow.Toggle(SettingId.CoverArt, settings.coverArt),
            )
            SettingsSection.System -> listOf(
                SettingRow.Info(SettingId.Network, address?.let { RowValue.Text(it, mono = true) } ?: RowValue.NoNetwork),
                SettingRow.Toggle(SettingId.Nerd, settings.nerd),
                SettingRow.Link(SettingId.Diagnostics, null),
                SettingRow.Link(SettingId.Reset, null, danger = true),
            )
            SettingsSection.About -> listOfNotNull(
                SettingRow.Info(SettingId.Version, RowValue.Version(app)),
                update.available?.let { SettingRow.Link(SettingId.NewVersion, RowValue.Text(it, mono = true)) },
                SettingRow.Toggle(SettingId.UpdateCheck, settings.updateCheck),
                SettingRow.Check(SettingId.CheckNow, update),
                SettingRow.Link(SettingId.Source, RowValue.Text(AppLinks.SOURCE_LABEL, mono = true)),
                SettingRow.Link(SettingId.Licence, RowValue.Text(AppLinks.LICENCE_ID)),
                SettingRow.Link(SettingId.Credits, null),
            )
        }
        return SettingsUiState(section, SettingsSection.entries, rows, app)
    }

    private fun accessRow(settings: ReceiverSettings) = SettingRow.Cycle(
        SettingId.Access,
        CycleOption.Access(settings.access),
        AccessMode.entries.map(CycleOption::Access),
    )

    private fun pairingRow(settings: ReceiverSettings) = SettingRow.Cycle(
        SettingId.Pairing,
        CycleOption.Pairing(settings.pairing),
        PairingExpiry.entries.map(CycleOption::Pairing),
    )

    private fun resolutionRow(settings: ReceiverSettings) = SettingRow.Cycle(
        SettingId.Resolution,
        CycleOption.Size(settings.resolution),
        Resolution.entries.map(CycleOption::Size),
    )

    private fun fpsRow(settings: ReceiverSettings) = SettingRow.Cycle(
        SettingId.Fps,
        CycleOption.FrameRate(settings.fps),
        MaxFps.entries.map(CycleOption::FrameRate),
    )

    /** The rename screen for the [text] being typed. */
    fun rename(text: String, deviceName: String): RenameUiState = RenameUiState(text, validateName(text), deviceName)

    /**
     * Why [name] cannot be the receiver's name, or null when it can (rules in [ReceiverName.problem]). A name
     * holding a NUL, a control character or a bidi override is [NameError.Invalid], so the screen asks the user
     * to remove that character rather than to type a name.
     */
    fun validateName(name: String): NameError? =
        when (ReceiverName.problem(name)) {
            null -> null
            ReceiverName.Problem.Empty -> NameError.Empty
            ReceiverName.Problem.Unsafe -> NameError.Invalid
            ReceiverName.Problem.TooLong -> NameError.TooLong
        }

    /** The longest name in characters, as the rename screen says (the byte limit still applies on top). */
    const val NAME_MAX_CHARS: Int = ReceiverName.MAX_CHARS

    /** Paired devices at [nowEpochS], in the engine's order. */
    fun pairedDevices(devices: List<PairedDevice>, settings: ReceiverSettings, nowEpochS: Long): PairedDevicesUiState =
        PairedDevicesUiState(
            devices = devices.map {
                PairedDeviceItem(it.id, ClientName.display(it.name), deviceStatus(it, nowEpochS), lastUsedDaysAgo(it, settings, nowEpochS))
            },
            pairingDays = settings.pairing.days,
        )

    /**
     * Whole days since [device] was last used, at [nowEpochS]. A pairing expires a set number of days after its
     * last use, so the last use is the expiry minus the current pairing time. Null when that cannot be known: a
     * blocked device, no expiry, or a pairing that never expires.
     */
    fun lastUsedDaysAgo(device: PairedDevice, settings: ReceiverSettings, nowEpochS: Long): Int? {
        if (device.blocked) return null
        val expires = device.expiresAtEpochS ?: return null
        val days = settings.pairing.days ?: return null
        val lastUse = expires - days * SECONDS_PER_DAY
        return (Math.floorDiv(nowEpochS - lastUse, SECONDS_PER_DAY)).toInt().coerceAtLeast(0)
    }

    /** Where [device] stands at [nowEpochS]; days left round up, so "1 day" lasts until the very end. */
    fun deviceStatus(device: PairedDevice, nowEpochS: Long): DeviceStatus {
        if (device.blocked) return DeviceStatus.Blocked
        val expires = device.expiresAtEpochS ?: return DeviceStatus.NeverExpires
        val left = expires - nowEpochS
        if (left <= 0) return DeviceStatus.Expired
        return DeviceStatus.Expires(((left + SECONDS_PER_DAY - 1) / SECONDS_PER_DAY).toInt())
    }

    /** The Diagnostics screen: the engine's snapshot plus the [platform] facts and logs, in the order given. */
    fun diagnostics(
        diagnostics: Diagnostics,
        app: AppInfo,
        platform: PlatformDiagnostics = PlatformDiagnostics(),
    ): DiagnosticsUiState = DiagnosticsUiState(
        app = app,
        nativeVersion = diagnostics.nativeVersion,
        deviceId = diagnostics.deviceId,
        address = diagnostics.address,
        mdnsRegistered = diagnostics.mdnsRegistered,
        multicastLockHeld = diagnostics.multicastLockHeld,
        overlayPermission = diagnostics.overlayPermission,
        capabilities = diagnostics.capabilities.sortedBy { it.name },
        droppedEvents = diagnostics.droppedEvents,
        platform = platform,
    )
}
