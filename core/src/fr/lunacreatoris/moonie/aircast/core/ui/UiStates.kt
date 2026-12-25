package fr.lunacreatoris.moonie.aircast.core.ui

import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.Capability
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.MaxFps
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.Resolution
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.update.UpdateCheck

/*
 * One immutable UI state per screen, built by the pure reducers of Reducers.kt. Screens are stateless
 * composables that take one of these plus callbacks. No English text lives here: screens turn the values into
 * words from their string resources, so these types stay language neutral.
 */

/** What the app is: shown on Home, in Settings and in About. */
data class AppInfo(
    /** The app's version name, e.g. "0.1.0". */
    val version: String,
    /** The ABI the app runs as, e.g. "arm64-v8a". */
    val abi: String,
    /** The TV's own name (e.g. "SHIELD"), which the receiver goes by unless the user renamed it. */
    val tvName: String = ReceiverSettings.DEFAULT_NAME,
)

/** The stream layer: which full screen or overlay the receiver shows now. */
sealed interface StreamUiState {
    data class Home(val home: HomeUiState) : StreamUiState

    data class Pin(val pin: PinUiState) : StreamUiState

    data class Ask(val ask: AskUiState) : StreamUiState

    data class Mirroring(val mirroring: MirroringUiState) : StreamUiState

    data class Audio(val audio: AudioUiState) : StreamUiState

    data class Lost(val lost: LostUiState) : StreamUiState
}

/** Home's status line. */
sealed interface HomeStatus {
    /** Waiting for a client, published on the network. */
    data object Ready : HomeStatus

    /** The engine cannot run; [code] is a native AC_ERR_* code. */
    data class Failed(val code: Int) : HomeStatus
}

data class HomeUiState(
    /** The name clients see in Screen Mirroring. */
    val name: String,
    /** Where clients reach the receiver, or null without a network. */
    val address: String?,
    /** Drives the access badge (PIN required, ask, open). */
    val access: AccessMode,
    val status: HomeStatus,
    val app: AppInfo,
    /** A newer published version ("1.2.3") for Home's sign, or null when none is known. */
    val update: String? = null,
)

data class PinUiState(
    /** The receiver's own name, shown at the top of the card. */
    val receiverName: String,
    val clientName: String,
    /** The PIN digits, one per box. */
    val digits: List<Char>,
    val secondsLeft: Int,
    /** Share of the code's life still left, 0..1, for the countdown bar. */
    val remaining: Float,
    /** Wrong codes typed so far for this pairing: more than zero shows the warning. */
    val wrongTries: Int,
    /** How long a pairing lasts, in days, or null when it never expires. */
    val pairingDays: Int?,
)

data class AskUiState(
    val requestId: Int,
    val receiverName: String,
    val clientName: String,
    val clientModel: String,
    /** How long the engine waits for the answer, in whole seconds: the overlay's countdown. */
    val timeoutS: Int = StreamReducers.ASK_TIMEOUT_S,
)

data class MirroringUiState(
    val clientName: String,
    val codec: VideoCodec,
    val width: Int,
    val height: Int,
    /** The nerd strip, or null when nerd mode is off or no stats arrived yet. */
    val nerd: NerdStripUiState?,
)

/**
 * The nerd strip over the picture. Each part is null when the stream does not carry it. One with [audio] and no
 * [video] is an audio-only stream's.
 */
data class NerdStripUiState(
    val video: NerdVideo?,
    val audio: NerdAudio?,
) {
    data class NerdVideo(
        val framesPerSecond: Double,
        /** The stream's lines, e.g. 1080 for 1920x1080. */
        val lines: Int,
        val codec: VideoCodec,
        val bitrateKbps: Int,
        val framesDropped: Long,
        val decodeLatencyMs: Double,
        /** Whether the frame rate is healthy (green) or low (warning colour). */
        val smooth: Boolean,
    )

    data class NerdAudio(
        val codec: String,
        val sampleRate: Int,
        val packetsDropped: Long,
        val avOffsetMs: Int,
        /** Measured audio clock error against the sender's clock, signed, in ms. */
        val syncErrorMs: Double = 0.0,
        /** Times the output ran dry. */
        val underruns: Long = 0,
    )
}

data class AudioUiState(
    val clientName: String,
    /** Null fields: the client sent no metadata. */
    val title: String?,
    val artist: String?,
    val album: String?,
    /** The encoded cover image, or null when there is none or the user turned cover art off. */
    val coverArt: ByteArray?,
    /** Where the track stands, or null when the client reports no progress. */
    val progress: AudioProgress? = null,
    /** Whether the client paused the track. */
    val paused: Boolean = false,
) {
    override fun equals(other: Any?): Boolean =
        other is AudioUiState &&
            clientName == other.clientName &&
            title == other.title &&
            artist == other.artist &&
            album == other.album &&
            coverArt.contentEquals(other.coverArt) &&
            progress == other.progress &&
            paused == other.paused

    override fun hashCode(): Int =
        (listOf(clientName, title, artist, album, progress).hashCode() * 31 + (coverArt?.contentHashCode() ?: 0)) * 31 +
            paused.hashCode()
}

data class LostUiState(
    val clientName: String,
    val reason: StopReason,
)

/** The quick menu opened with OK while a stream plays. */
data class QuickMenuUiState(
    val nerd: Boolean,
    val muted: Boolean,
    val avOffsetMs: Int,
    /** Whether the A/V control can still go down or up. */
    val canDecreaseAvOffset: Boolean,
    val canIncreaseAvOffset: Boolean,
)

/** The five settings sections, in nav order. */
enum class SettingsSection {
    Receiver,
    Devices,
    Playback,
    System,
    About,
}

/** Every settings row; a screen maps each to its label and hint resources. */
enum class SettingId {
    Name,
    Access,
    StartOnBoot,
    ShowOnConnect,
    Takeover,
    PairedDevices,
    Pairing,
    Resolution,
    Fps,
    Hevc,
    ScreenBorder,
    AvSync,
    CoverArt,
    Network,
    Nerd,
    Diagnostics,
    Reset,
    Version,
    NewVersion,
    UpdateCheck,
    CheckNow,
    Source,
    Licence,
    Credits,
}

/** A row's shape: link, toggle, cycle, stepper or info. */
sealed interface SettingRow {
    val id: SettingId

    /** Opens another screen. [value] is shown before the chevron, null for none. */
    data class Link(
        override val id: SettingId,
        val value: RowValue?,
        /** Drawn in the danger colour (Reset). */
        val danger: Boolean = false,
    ) : SettingRow

    data class Toggle(override val id: SettingId, val on: Boolean) : SettingRow

    /** Steps through [options] with left and right; [selected] is one of them. */
    data class Cycle(override val id: SettingId, val selected: CycleOption, val options: List<CycleOption>) :
        SettingRow

    /** A number moved by [step] within [range]. */
    data class Stepper(override val id: SettingId, val value: Int, val range: IntRange, val step: Int) : SettingRow

    /** A read-only value. */
    data class Info(override val id: SettingId, val value: RowValue) : SettingRow

    /** Runs the update check when pressed, with no chevron; its hint follows [status]. */
    data class Check(override val id: SettingId = SettingId.CheckNow, val status: UpdateStatus) : SettingRow
}

/** How the last check shown in place ended. */
enum class UpdateResult {
    Newer,
    Latest,
    Failed,
}

/** Where the update check stands, for Home and Settings > About. */
data class UpdateStatus(
    /** A check started with Check now is running. */
    val checking: Boolean = false,
    /** The result of the last Check now, until About is opened again; null for none. */
    val result: UpdateResult? = null,
    /** The newer version found by the last successful check ("1.2.3"), or null. */
    val available: String? = null,
)

/** A value shown at the end of a row. */
sealed interface RowValue {
    /** Free text, shown as is (a name, an address). [mono] picks the monospaced font. */
    data class Text(val text: String, val mono: Boolean = false) : RowValue

    /** A count (paired devices). */
    data class Count(val count: Int) : RowValue

    /** The app's version and ABI. */
    data class Version(val app: AppInfo) : RowValue

    /** No network address yet. */
    data object NoNetwork : RowValue
}

/** The value of a cycle row: one of the setting enums. */
sealed interface CycleOption {
    data class Access(val mode: AccessMode) : CycleOption

    data class Pairing(val expiry: PairingExpiry) : CycleOption

    data class Size(val resolution: Resolution) : CycleOption

    data class FrameRate(val fps: MaxFps) : CycleOption
}

data class SettingsUiState(
    val section: SettingsSection,
    val sections: List<SettingsSection>,
    val rows: List<SettingRow>,
    val app: AppInfo,
)

/** Why a typed receiver name cannot be saved. */
enum class NameError {
    /** Nothing that shows: empty, spaces only, or invisible characters only. */
    Empty,

    /** Over the character limit or the DNS label byte limit, once trimmed. */
    TooLong,

    /** Holds a NUL, a control character, a line separator or a bidi override, which cannot be announced. */
    Invalid,
}

data class RenameUiState(
    val text: String,
    /** Null when the name can be saved. */
    val error: NameError?,
    /** The TV's own name, offered as a one-press choice. */
    val deviceName: String,
)

/** Where a paired device stands. */
sealed interface DeviceStatus {
    /** Must pair again in [daysLeft] days (at least 1). */
    data class Expires(val daysLeft: Int) : DeviceStatus

    /** Its pairing never expires. */
    data object NeverExpires : DeviceStatus

    /** Its pairing ran out: it must enter the PIN again. */
    data object Expired : DeviceStatus

    /** Refused without asking. */
    data object Blocked : DeviceStatus
}

data class PairedDeviceItem(
    val id: DeviceId,
    val name: String,
    val status: DeviceStatus,
    /**
     * Whole days since the device last connected (0 for today), or null when unknown: a blocked device, or a
     * pairing that never expires (the store keeps the expiry, counted from the last use, not the use itself).
     */
    val lastUsedDaysAgo: Int? = null,
) {
    val blocked: Boolean get() = status == DeviceStatus.Blocked

    /** Only an unblocked device offers Remove. */
    val canRemove: Boolean get() = !blocked
}

data class PairedDevicesUiState(
    val devices: List<PairedDeviceItem>,
    /** How long a pairing lasts, in days, or null for never. */
    val pairingDays: Int?,
) {
    val empty: Boolean get() = devices.isEmpty()
}

data class DiagnosticsUiState(
    val app: AppInfo,
    val nativeVersion: String,
    val deviceId: DeviceId,
    val address: String?,
    val mdnsRegistered: Boolean,
    val multicastLockHeld: Boolean,
    val overlayPermission: Boolean,
    /** Sorted by name, so the screen and its golden never depend on set order. */
    val capabilities: List<Capability>,
    val droppedEvents: Long,
    /** The box, its decoders and the recent logs, from the platform layer. */
    val platform: PlatformDiagnostics = PlatformDiagnostics(),
)

/** The About links that never change. */
object AppLinks {
    /** The public repository, encoded in the Source QR (a derived asset). */
    const val SOURCE_URL: String = "https://github.com/LunaCreatoris/Moonie-AirCast"

    /** The same, as shown on screen. */
    const val SOURCE_LABEL: String = "github.com/LunaCreatoris/Moonie-AirCast"

    const val LICENCE_ID: String = "GPL-3.0-or-later"

    /** The latest release's page, encoded in the release QR (a derived asset): never an address from the server. */
    const val RELEASE_LATEST_URL: String = UpdateCheck.LATEST_RELEASE_PAGE

    /** The same, as shown on screen. */
    const val RELEASE_LATEST_LABEL: String = "github.com/LunaCreatoris/Moonie-AirCast/releases/latest"
}
