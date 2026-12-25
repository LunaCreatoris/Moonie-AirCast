package fr.lunacreatoris.moonie.aircast.ui.screens.stream

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.ClientName
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.fake.FakeEngine
import fr.lunacreatoris.moonie.aircast.core.fake.FakeFixtures
import fr.lunacreatoris.moonie.aircast.core.fake.FakeScenario
import fr.lunacreatoris.moonie.aircast.core.ui.AppInfo
import fr.lunacreatoris.moonie.aircast.core.ui.AskUiState
import fr.lunacreatoris.moonie.aircast.core.ui.AudioProgress
import fr.lunacreatoris.moonie.aircast.core.ui.AudioUiState
import fr.lunacreatoris.moonie.aircast.core.ui.HomeUiState
import fr.lunacreatoris.moonie.aircast.core.ui.LostUiState
import fr.lunacreatoris.moonie.aircast.core.ui.NoPictureUiState
import fr.lunacreatoris.moonie.aircast.core.ui.PinUiState
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import fr.lunacreatoris.moonie.aircast.core.ui.StreamUiState

/** Stream screen states, each built the way the app builds it: a fake engine scenario through the reducers. */
internal object StreamFixtures {
    val app = AppInfo(FakeFixtures.APP_VERSION, FakeFixtures.ABI)
    val settings = ReceiverSettings(customName = FakeFixtures.RECEIVER_NAME)

    /** The newer version the update check found, on Home's sign. */
    const val NEWER_VERSION: String = "0.2.0"

    /** The mockup's track position: 1:24 of 3:41. */
    val progress = AudioProgress(positionMs = 84_000, durationMs = 221_000)

    fun stream(scenario: FakeScenario, settings: ReceiverSettings = this.settings): StreamUiState =
        Reducers.stream(FakeEngine(scenario).state.value, settings, app)

    fun home(access: AccessMode): HomeUiState =
        (stream(FakeScenario.Idle, settings.copy(access = access)) as StreamUiState.Home).home

    /** A receiver name long enough that Home shrinks it below the hero size to keep it on one line. */
    const val LONG_NAME = "Living Room Shield Upstairs"

    /** A receiver name too long for one line even at the hero's floor: it ends in an ellipsis. */
    const val LONGEST_NAME = "The receiver in the big living room upstairs, by the window"

    /** Home with the receiver named [name] (the engine advertises the name it was started with). */
    fun homeNamed(name: String): HomeUiState = home(AccessMode.PIN).copy(name = name)

    fun homeError(): HomeUiState = (stream(FakeScenario.Error) as StreamUiState.Home).home

    fun pin(scenario: FakeScenario = FakeScenario.Pin): PinUiState = (stream(scenario) as StreamUiState.Pin).pin

    fun ask(): AskUiState = (stream(FakeScenario.Ask) as StreamUiState.Ask).ask

    /** The Ask state of a client that calls itself [rawName], cleaned by the reducers as the app does. */
    fun ask(rawName: String): AskUiState {
        val pending = FakeEngine(FakeScenario.Ask).state.value as ReceiverState.AskPending
        val renamed = pending.copy(client = pending.client.copy(name = rawName))
        return (Reducers.stream(renamed, settings, app) as StreamUiState.Ask).ask
    }

    fun lost(): LostUiState = (stream(FakeScenario.Lost) as StreamUiState.Lost).lost

    /** The Connection lost state of a client that calls itself [rawName], cleaned by the reducers. */
    fun lost(rawName: String): LostUiState {
        val lost = FakeEngine(FakeScenario.Lost).state.value as ReceiverState.ConnectionLost
        val renamed = lost.copy(client = lost.client.copy(name = rawName))
        return (Reducers.stream(renamed, settings, app) as StreamUiState.Lost).lost
    }

    /** The No picture card of a client that calls itself [rawName], cleaned as the card's reducer does. */
    fun noPicture(rawName: String): NoPictureUiState = NoPictureUiState(ClientName.display(rawName))

    /**
     * Client names a hostile device could announce, raw: the reducers clean them ([ClientName.display]) and the
     * goldens pin what is left on screen.
     */
    object HostileNames {
        // Declared first: the names below are built from it when the object initialises.
        private val MARKS_ABOVE: List<String> = listOf(
            "\u0300", "\u0301", "\u0302", "\u0303", "\u0304", "\u0306",
            "\u0307", "\u0308", "\u0309", "\u030A", "\u030B", "\u030C",
        )
        private val MARKS_BELOW: List<String> = listOf(
            "\u0316", "\u0317", "\u0318", "\u0319", "\u031C", "\u031D",
            "\u031E", "\u031F", "\u0320", "\u0323", "\u0324", "\u0325",
        )

        /** Twelve combining marks above each base, past the cap: the screen gets eight per base, the most allowed. */
        val STACKED_MARKS: String =
            listOf("Z", "A", "L").joinToString("") { base -> base + MARKS_ABOVE.joinToString("") }

        /** The same past the cap with combining marks below each base: eight per base hang under the line. */
        val STACKED_MARKS_BELOW: String =
            listOf("Z", "A", "L").joinToString("") { base -> base + MARKS_BELOW.joinToString("") }

        /** Fullwidth letters, three UTF-8 bytes each, past the size of an mDNS label: cut to 21 of them, 63 bytes. */
        val WIDE: String = "\uFF37".repeat(30)

        /** An Arabic name opened by a right-to-left override, which the screen replaces and trims away. */
        const val RTL: String = "\u202E\u0622\u064A\u0628\u0627\u062F \u063A\u0631\u0641\u0629 \u0627\u0644\u062C\u0644\u0648\u0633"
    }

    fun audio(coverArt: Boolean = true, scenario: FakeScenario = FakeScenario.AudioCover): AudioUiState =
        (stream(scenario, settings.copy(coverArt = coverArt)) as StreamUiState.Audio).audio
}
