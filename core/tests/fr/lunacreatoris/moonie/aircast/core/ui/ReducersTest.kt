package fr.lunacreatoris.moonie.aircast.core.ui

import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.AudioMetadata
import fr.lunacreatoris.moonie.aircast.core.AudioStats
import fr.lunacreatoris.moonie.aircast.core.Capability
import fr.lunacreatoris.moonie.aircast.core.ClientInfo
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.Diagnostics
import fr.lunacreatoris.moonie.aircast.core.MaxFps
import fr.lunacreatoris.moonie.aircast.core.PairedDevice
import fr.lunacreatoris.moonie.aircast.core.PairingExpiry
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.Resolution
import fr.lunacreatoris.moonie.aircast.core.StopReason
import fr.lunacreatoris.moonie.aircast.core.StreamStats
import fr.lunacreatoris.moonie.aircast.core.VideoCodec
import fr.lunacreatoris.moonie.aircast.core.VideoStats
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertIs
import kotlin.test.assertNull
import kotlin.test.assertTrue

class ReducersTest {
    private val app = AppInfo("0.1.0", "arm64-v8a")
    private val client = ClientInfo("MacBook Pro", "Mac15,7", DeviceId("mac"))
    private val settings = ReceiverSettings(customName = "Den")
    private val video = VideoStats(VideoCodec.H265, 3840, 2160, 59.9, 25_000, 1, 3.2)
    private val audio = AudioStats("AAC-ELD", 44_100, 2, 4, 20)

    @Test
    fun `idle shows home ready with the engine's name and the access mode`() {
        val ui = Reducers.stream(ReceiverState.Idle("Kitchen", "192.0.2.2"), settings.copy(access = AccessMode.OPEN), app)
        assertEquals(
            StreamUiState.Home(HomeUiState("Kitchen", "192.0.2.2", AccessMode.OPEN, HomeStatus.Ready, app)),
            ui,
        )
    }

    @Test
    fun `idle without a network keeps a null address`() {
        val ui = assertIs<StreamUiState.Home>(Reducers.stream(ReceiverState.Idle("Kitchen", null), settings, app))
        assertNull(ui.home.address)
    }

    @Test
    fun `error keeps home with the failure as status`() {
        val ui = assertIs<StreamUiState.Home>(Reducers.stream(ReceiverState.Error(-5), settings, app))
        assertEquals(HomeStatus.Failed(-5), ui.home.status)
        assertEquals("Den", ui.home.name)
        assertNull(ui.home.address)
    }

    @Test
    fun `pin splits the digits and measures the countdown`() {
        val ui = assertIs<StreamUiState.Pin>(
            Reducers.stream(ReceiverState.PinShown("4819", client, 30, 0), settings, app),
        )
        assertEquals(listOf('4', '8', '1', '9'), ui.pin.digits)
        assertEquals(30, ui.pin.secondsLeft)
        assertEquals(0.5f, ui.pin.remaining)
        assertEquals(0, ui.pin.wrongTries)
        assertEquals("Den", ui.pin.receiverName)
        assertEquals("MacBook Pro", ui.pin.clientName)
        assertEquals(30, ui.pin.pairingDays)
    }

    @Test
    fun `pin countdown is clamped and wrong tries carried`() {
        val over = assertIs<StreamUiState.Pin>(
            Reducers.stream(ReceiverState.PinShown("0000", client, 600, 2), settings, app),
        )
        assertEquals(1f, over.pin.remaining)
        assertEquals(2, over.pin.wrongTries)
        val under = assertIs<StreamUiState.Pin>(
            Reducers.stream(ReceiverState.PinShown("0000", client, -3, -1), settings, app),
        )
        assertEquals(0, under.pin.secondsLeft)
        assertEquals(0f, under.pin.remaining)
        assertEquals(0, under.pin.wrongTries)
    }

    @Test
    fun `pin with a forever pairing has no day count`() {
        val ui = assertIs<StreamUiState.Pin>(
            Reducers.stream(ReceiverState.PinShown("1234", client, 60, 0), settings.copy(pairing = PairingExpiry.Forever), app),
        )
        assertNull(ui.pin.pairingDays)
    }

    @Test
    fun `ask carries the request and the client`() {
        val ui = Reducers.stream(ReceiverState.AskPending(9, client), settings, app)
        assertEquals(StreamUiState.Ask(AskUiState(9, "Den", "MacBook Pro", "Mac15,7")), ui)
    }

    @Test
    fun `mirroring without nerd mode has no strip`() {
        val ui = assertIs<StreamUiState.Mirroring>(
            Reducers.stream(ReceiverState.Mirroring(client, VideoCodec.H265, 3840, 2160), settings, app, StreamStats(video, audio)),
        )
        assertEquals(MirroringUiState("MacBook Pro", VideoCodec.H265, 3840, 2160, null), ui.mirroring)
    }

    @Test
    fun `mirroring with nerd mode shows video and audio figures`() {
        val ui = assertIs<StreamUiState.Mirroring>(
            Reducers.stream(
                ReceiverState.Mirroring(client, VideoCodec.H265, 3840, 2160),
                settings.copy(nerd = true),
                app,
                StreamStats(video, audio),
            ),
        )
        val nerd = ui.mirroring.nerd!!
        assertEquals(NerdStripUiState.NerdVideo(59.9, 2160, VideoCodec.H265, 25_000, 1, 3.2, smooth = true), nerd.video)
        assertEquals(NerdStripUiState.NerdAudio("AAC-ELD", 44_100, 4, 20), nerd.audio)
    }

    @Test
    fun `nerd strip handles missing parts and low frame rates`() {
        val on = settings.copy(nerd = true)
        assertNull(Reducers.nerdStrip(on, null))
        assertNull(Reducers.nerdStrip(on, StreamStats(null, null)))
        val videoOnly = Reducers.nerdStrip(on, StreamStats(video.copy(framesPerSecond = 24.0, width = 720, height = 1280), null))!!
        assertNull(videoOnly.audio)
        assertEquals(false, videoOnly.video!!.smooth)
        assertEquals(720, videoOnly.video.lines)
        val audioOnly = Reducers.nerdStrip(on, StreamStats(null, audio))!!
        assertNull(audioOnly.video)
    }

    @Test
    fun `audio only shows metadata and cover art`() {
        val art = byteArrayOf(1, 2, 3)
        val ui = assertIs<StreamUiState.Audio>(
            Reducers.stream(ReceiverState.AudioOnly(client, AudioMetadata("T", "A", "B"), art), settings, app),
        )
        assertEquals("T", ui.audio.title)
        assertEquals("A", ui.audio.artist)
        assertEquals("B", ui.audio.album)
        assertContentEquals(art, ui.audio.coverArt)
    }

    @Test
    fun `audio only without metadata, blank fields or cover art turned off`() {
        val none = assertIs<StreamUiState.Audio>(
            Reducers.stream(ReceiverState.AudioOnly(client, null, null), settings, app),
        )
        assertEquals(AudioUiState("MacBook Pro", null, null, null, null), none.audio)
        val blank = assertIs<StreamUiState.Audio>(
            Reducers.stream(ReceiverState.AudioOnly(client, AudioMetadata(" ", "", "Al"), byteArrayOf(1)), settings.copy(coverArt = false), app),
        )
        assertNull(blank.audio.title)
        assertNull(blank.audio.artist)
        assertEquals("Al", blank.audio.album)
        assertNull(blank.audio.coverArt)
        val empty = assertIs<StreamUiState.Audio>(
            Reducers.stream(ReceiverState.AudioOnly(client, null, ByteArray(0)), settings, app),
        )
        assertNull(empty.audio.coverArt)
    }

    @Test
    fun `audio carries the track progress and the pause`() {
        val progress = AudioProgress(84_000, 221_000)
        val playing = assertIs<StreamUiState.Audio>(
            Reducers.stream(ReceiverState.AudioOnly(client, null, null, progress), settings, app),
        )
        assertEquals(progress, playing.audio.progress)
        assertEquals(false, playing.audio.paused)
        val paused = assertIs<StreamUiState.Audio>(
            Reducers.stream(ReceiverState.AudioOnly(client, null, null, progress, paused = true), settings, app),
        )
        assertEquals(progress, paused.audio.progress)
        assertTrue(paused.audio.paused)
        assertTrue(paused != playing)
    }

    @Test
    fun `audio without a known length shows no progress`() {
        for (progress in listOf(null, AudioProgress(5_000, 0), AudioProgress(5_000, -1))) {
            val ui = assertIs<StreamUiState.Audio>(
                Reducers.stream(ReceiverState.AudioOnly(client, null, null, progress), settings, app),
            )
            assertNull(ui.audio.progress, "progress $progress")
        }
    }

    @Test
    fun `audio-only nerd strip shows the audio figures and never a video part`() {
        val on = settings.copy(nerd = true)
        val alac = AudioStats("ALAC", 44_100, 2, 0, 0, syncErrorMs = -1.4, underruns = 3)
        val state = ReceiverState.AudioOnly(client, null, null)
        val strip = Reducers.nerdStrip(on, StreamStats(video, alac), state)!!
        assertNull(strip.video)
        assertEquals(NerdStripUiState.NerdAudio("ALAC", 44_100, 0, 0, syncErrorMs = -1.4, underruns = 3), strip.audio)
        assertNull(Reducers.nerdStrip(on, StreamStats(video, null), state))
        assertNull(Reducers.nerdStrip(on, null, state))
        assertNull(Reducers.nerdStrip(settings, StreamStats(null, alac), state))
    }

    @Test
    fun `mirroring nerd strip is the same with or without the state`() {
        val on = settings.copy(nerd = true)
        val stats = StreamStats(video, audio)
        assertEquals(
            Reducers.nerdStrip(on, stats),
            Reducers.nerdStrip(on, stats, ReceiverState.Mirroring(client, VideoCodec.H265, 3840, 2160)),
        )
    }

    @Test
    fun `connection lost carries the client and the reason`() {
        val ui = Reducers.stream(ReceiverState.ConnectionLost(client, StopReason.WATCHDOG), settings, app)
        assertEquals(StreamUiState.Lost(LostUiState("MacBook Pro", StopReason.WATCHDOG)), ui)
    }

    @Test
    fun `without a custom name every screen shows the TV's name`() {
        val tv = app.copy(tvName = "SHIELD")
        val following = settings.copy(customName = null)
        val error = assertIs<StreamUiState.Home>(Reducers.stream(ReceiverState.Error(-5), following, tv))
        assertEquals("SHIELD", error.home.name)
        val pin = assertIs<StreamUiState.Pin>(Reducers.stream(ReceiverState.PinShown("4819", client, 30, 0), following, tv))
        assertEquals("SHIELD", pin.pin.receiverName)
        val ask = assertIs<StreamUiState.Ask>(Reducers.stream(ReceiverState.AskPending(7, client), following, tv))
        assertEquals("SHIELD", ask.ask.receiverName)
        val row = Reducers.settings(SettingsSection.Receiver, following, tv, 0, null).rows.first()
        assertEquals(SettingRow.Link(SettingId.Name, RowValue.Text("SHIELD")), row)
    }

    @Test
    fun `a custom name wins over the TV's name on every screen`() {
        val tv = app.copy(tvName = "SHIELD")
        val pin = assertIs<StreamUiState.Pin>(Reducers.stream(ReceiverState.PinShown("4819", client, 30, 0), settings, tv))
        assertEquals("Den", pin.pin.receiverName)
        val row = Reducers.settings(SettingsSection.Receiver, settings, tv, 0, null).rows.first()
        assertEquals(SettingRow.Link(SettingId.Name, RowValue.Text("Den")), row)
    }

    @Test
    fun `quick menu reflects nerd, mute and the offset limits`() {
        assertEquals(QuickMenuUiState(false, false, 0, true, true), Reducers.quickMenu(settings, muted = false))
        assertEquals(QuickMenuUiState(true, true, 500, true, false), Reducers.quickMenu(settings.copy(nerd = true, avOffsetMs = 500), true))
        assertEquals(QuickMenuUiState(false, false, -500, false, true), Reducers.quickMenu(settings.copy(avOffsetMs = -900), false))
    }

    @Test
    fun `receiver section rows`() {
        val ui = Reducers.settings(SettingsSection.Receiver, settings.copy(takeover = true), app, 3, null)
        assertEquals(SettingsSection.entries, ui.sections)
        assertEquals(
            listOf(
                SettingRow.Link(SettingId.Name, RowValue.Text("Den")),
                SettingRow.Cycle(SettingId.Access, CycleOption.Access(AccessMode.PIN), AccessMode.entries.map(CycleOption::Access)),
                SettingRow.Toggle(SettingId.StartOnBoot, true),
                SettingRow.Toggle(SettingId.ShowOnConnect, true),
                SettingRow.Toggle(SettingId.Takeover, true),
            ),
            ui.rows,
        )
    }

    @Test
    fun `devices section rows`() {
        val ui = Reducers.settings(SettingsSection.Devices, settings.copy(pairing = PairingExpiry.Days7), app, 3, null)
        assertEquals(
            listOf(
                SettingRow.Link(SettingId.PairedDevices, RowValue.Count(3)),
                SettingRow.Cycle(SettingId.Pairing, CycleOption.Pairing(PairingExpiry.Days7), PairingExpiry.entries.map(CycleOption::Pairing)),
            ),
            ui.rows,
        )
        val negative = Reducers.settings(SettingsSection.Devices, settings, app, -1, null)
        assertEquals(SettingRow.Link(SettingId.PairedDevices, RowValue.Count(0)), negative.rows.first())
    }

    @Test
    fun `playback section rows`() {
        val ui = Reducers.settings(
            SettingsSection.Playback,
            settings.copy(resolution = Resolution.R1280x720, fps = MaxFps.Fps30, hevc = false, avOffsetMs = 9_999, screenBorderPermille = 9_999, coverArt = false),
            app,
            0,
            null,
        )
        assertEquals(
            listOf(
                SettingRow.Cycle(SettingId.Resolution, CycleOption.Size(Resolution.R1280x720), Resolution.entries.map(CycleOption::Size)),
                SettingRow.Cycle(SettingId.Fps, CycleOption.FrameRate(MaxFps.Fps30), MaxFps.entries.map(CycleOption::FrameRate)),
                SettingRow.Toggle(SettingId.Hevc, false),
                SettingRow.Stepper(SettingId.ScreenBorder, 100, 0..100, 5),
                SettingRow.Stepper(SettingId.AvSync, 500, -500..500, 10),
                SettingRow.Toggle(SettingId.CoverArt, false),
            ),
            ui.rows,
        )
    }

    @Test
    fun `system section rows, with and without a network`() {
        val ui = Reducers.settings(SettingsSection.System, settings, app, 0, "192.0.2.2")
        assertEquals(
            listOf(
                SettingRow.Info(SettingId.Network, RowValue.Text("192.0.2.2", mono = true)),
                SettingRow.Toggle(SettingId.Nerd, false),
                SettingRow.Link(SettingId.Diagnostics, null),
                SettingRow.Link(SettingId.Reset, null, danger = true),
            ),
            ui.rows,
        )
        val offline = Reducers.settings(SettingsSection.System, settings, app, 0, null)
        assertEquals(SettingRow.Info(SettingId.Network, RowValue.NoNetwork), offline.rows.first())
    }

    @Test
    fun `about section rows`() {
        val ui = Reducers.settings(SettingsSection.About, settings, app, 0, null)
        assertEquals(
            listOf(
                SettingRow.Info(SettingId.Version, RowValue.Version(app)),
                SettingRow.Toggle(SettingId.UpdateCheck, false),
                SettingRow.Check(SettingId.CheckNow, UpdateStatus()),
                SettingRow.Link(SettingId.Source, RowValue.Text("github.com/LunaCreatoris/Moonie-AirCast", mono = true)),
                SettingRow.Link(SettingId.Licence, RowValue.Text("GPL-3.0-or-later")),
                SettingRow.Link(SettingId.Credits, null),
            ),
            ui.rows,
        )
        assertTrue(AppLinks.SOURCE_URL.endsWith(AppLinks.SOURCE_LABEL))
    }

    @Test
    fun `about shows a new version row only while a newer version is known`() {
        val status = UpdateStatus(checking = false, result = UpdateResult.Newer, available = "0.2.0")
        val ui = Reducers.settings(SettingsSection.About, settings.copy(updateCheck = true), app, 0, null, update = status)
        assertEquals(
            listOf(
                SettingRow.Info(SettingId.Version, RowValue.Version(app)),
                SettingRow.Link(SettingId.NewVersion, RowValue.Text("0.2.0", mono = true)),
                SettingRow.Toggle(SettingId.UpdateCheck, true),
                SettingRow.Check(SettingId.CheckNow, status),
                SettingRow.Link(SettingId.Source, RowValue.Text("github.com/LunaCreatoris/Moonie-AirCast", mono = true)),
                SettingRow.Link(SettingId.Licence, RowValue.Text("GPL-3.0-or-later")),
                SettingRow.Link(SettingId.Credits, null),
            ),
            ui.rows,
        )
        val failed = UpdateStatus(result = UpdateResult.Failed)
        val rows = Reducers.settings(SettingsSection.About, settings, app, 0, null, update = failed).rows
        assertTrue(rows.none { it.id == SettingId.NewVersion })
        assertEquals(SettingRow.Check(SettingId.CheckNow, failed), rows.single { it.id == SettingId.CheckNow })
    }

    @Test
    fun `the release address is the latest release of the public repository`() {
        assertEquals("https://github.com/LunaCreatoris/Moonie-AirCast/releases/latest", AppLinks.RELEASE_LATEST_URL)
        assertEquals("https://" + AppLinks.RELEASE_LATEST_LABEL, AppLinks.RELEASE_LATEST_URL)
        assertTrue(AppLinks.RELEASE_LATEST_URL.startsWith(AppLinks.SOURCE_URL + "/"))
    }

    @Test
    fun `home carries a newer version for its sign, on every home case`() {
        for (state in listOf(ReceiverState.Idle("Kitchen", "192.0.2.2"), ReceiverState.Error(-5), ReceiverState.PinBraked(client, "192.0.2.2"))) {
            val home = assertIs<StreamUiState.Home>(Reducers.stream(state, settings, app, update = "0.2.0")).home
            assertEquals("0.2.0", home.update, "$state")
            assertNull(assertIs<StreamUiState.Home>(Reducers.stream(state, settings, app)).home.update, "$state")
        }
    }

    @Test
    fun `every setting id appears in exactly one section`() {
        val update = UpdateStatus(available = "0.2.0")
        val ids = SettingsSection.entries.flatMap { Reducers.settings(it, settings, app, 0, null, update = update).rows.map(SettingRow::id) }
        assertEquals(SettingId.entries.sorted(), ids.sorted())
    }

    @Test
    fun `name validation`() {
        assertEquals(NameError.Empty, Reducers.validateName(""))
        assertEquals(NameError.Empty, Reducers.validateName("   "))
        assertNull(Reducers.validateName("Den"))
        assertNull(Reducers.validateName("a".repeat(40)))
        assertEquals(NameError.TooLong, Reducers.validateName("a".repeat(41)))
        // 21 three-byte characters: 21 characters but 63 bytes, still fits.
        assertNull(Reducers.validateName("\u20ac".repeat(21)))
        // 22 of them: 66 bytes, over the DNS label limit although under 40 characters.
        assertEquals(NameError.TooLong, Reducers.validateName("\u20ac".repeat(22)))
        // Emoji count as one character each (code points, not UTF-16 units): 10 of them are 40 bytes.
        assertNull(Reducers.validateName("\ud83c\udf19".repeat(10)))
        assertEquals(RenameUiState("", NameError.Empty, "SHIELD"), Reducers.rename("", "SHIELD"))
        assertEquals(RenameUiState("Den\u0007", NameError.Invalid, "SHIELD"), Reducers.rename("Den\u0007", "SHIELD"))
        assertEquals(RenameUiState("Den", null, "SHIELD"), Reducers.rename("Den", "SHIELD"))
    }

    @Test
    fun `a name with control or bidi characters is invalid, not empty`() {
        // Control characters, line breaks and NUL cannot be announced over mDNS or passed as a C string.
        assertEquals(NameError.Invalid, Reducers.validateName("Den\u0000"))
        assertEquals(NameError.Invalid, Reducers.validateName("\u0000"))
        assertEquals(NameError.Invalid, Reducers.validateName("Den\u0007"))
        assertEquals(NameError.Invalid, Reducers.validateName("Den\nTV"))
        assertEquals(NameError.Invalid, Reducers.validateName("Den\u001BTV"))
        assertEquals(NameError.Invalid, Reducers.validateName("Den\u2028TV"))
        // Bidi embeddings, overrides and isolates could make the name read as something else.
        assertEquals(NameError.Invalid, Reducers.validateName("Den\u202ETV"))
        assertEquals(NameError.Invalid, Reducers.validateName("\u2066Den\u2069"))
        // An invalid character wins over the other problems: the user has to remove it whatever the length.
        assertEquals(NameError.Invalid, Reducers.validateName("a".repeat(50) + "\u0000"))
        assertEquals(NameError.Invalid, Reducers.validateName("  \u0000  "))
    }

    @Test
    fun `spaces and invisible characters alone are empty, not invalid`() {
        assertEquals(NameError.Empty, Reducers.validateName("     "))
        assertEquals(NameError.Empty, Reducers.validateName("\t"))
        assertEquals(NameError.Empty, Reducers.validateName("\u200B\u200D\uFEFF"))
        assertEquals(NameError.Empty, Reducers.validateName("\u3164"))
    }

    @Test
    fun `length is measured after trimming`() {
        // Surrounding spaces are dropped before the limit is checked.
        assertNull(Reducers.validateName("   " + "a".repeat(40) + "   "))
        assertEquals(NameError.TooLong, Reducers.validateName("   " + "a".repeat(41) + "   "))
        assertEquals(NameError.TooLong, Reducers.validateName(" " + "\u20ac".repeat(22) + " "))
    }

    @Test
    fun `device status at a given time`() {
        val now = 1_000_000L
        val day = 86_400L
        fun device(expires: Long?, blocked: Boolean = false) = PairedDevice(DeviceId("d"), "d", 0, expires, blocked)
        assertEquals(DeviceStatus.Blocked, Reducers.deviceStatus(device(now + day, blocked = true), now))
        assertEquals(DeviceStatus.NeverExpires, Reducers.deviceStatus(device(null), now))
        assertEquals(DeviceStatus.Expired, Reducers.deviceStatus(device(now), now))
        assertEquals(DeviceStatus.Expired, Reducers.deviceStatus(device(now - 1), now))
        assertEquals(DeviceStatus.Expires(1), Reducers.deviceStatus(device(now + 1), now))
        assertEquals(DeviceStatus.Expires(1), Reducers.deviceStatus(device(now + day), now))
        assertEquals(DeviceStatus.Expires(2), Reducers.deviceStatus(device(now + day + 1), now))
        assertEquals(DeviceStatus.Expires(30), Reducers.deviceStatus(device(now + 30 * day), now))
    }

    @Test
    fun `paired devices keep the engine's order, empty or not`() {
        val now = 1_000_000L
        val list = listOf(
            PairedDevice(DeviceId("b"), "B", 0, null, blocked = true),
            PairedDevice(DeviceId("a"), "A", 0, now + 86_400L, blocked = false),
        )
        val ui = Reducers.pairedDevices(list, settings, now)
        assertEquals(listOf("b", "a"), ui.devices.map { it.id.value })
        assertEquals(false, ui.devices[0].canRemove)
        assertEquals(true, ui.devices[0].blocked)
        assertEquals(true, ui.devices[1].canRemove)
        assertEquals(30, ui.pairingDays)
        assertEquals(false, ui.empty)
        assertEquals(true, Reducers.pairedDevices(emptyList(), settings, now).empty)
    }

    @Test
    fun `diagnostics sort the capabilities`() {
        val d = Diagnostics(
            appVersion = "0.1.0",
            nativeVersion = "n",
            deviceId = DeviceId("02:00:00:00:00:01"),
            address = null,
            mdnsRegistered = false,
            multicastLockHeld = true,
            overlayPermission = false,
            capabilities = linkedSetOf(Capability.MUTE, Capability.ASK, Capability.AUDIO),
            droppedEvents = 7,
        )
        val ui = Reducers.diagnostics(d, app)
        assertEquals(listOf(Capability.ASK, Capability.AUDIO, Capability.MUTE), ui.capabilities)
        assertEquals(7, ui.droppedEvents)
        assertEquals(false, ui.mdnsRegistered)
        assertEquals(true, ui.multicastLockHeld)
        assertEquals(app, ui.app)
    }

    @Test
    fun `every client name reaches the screens cleaned of line breaks and controls`() {
        val hostile = client.copy(name = "\n".repeat(60) + "Evil\u202E\u0007Mac" + "\n".repeat(60))
        val clean = "Evil Mac"
        val pin = assertIs<StreamUiState.Pin>(Reducers.stream(ReceiverState.PinShown("4819", hostile, 30, 0), settings, app))
        assertEquals(clean, pin.pin.clientName)
        val ask = assertIs<StreamUiState.Ask>(Reducers.stream(ReceiverState.AskPending(7, hostile), settings, app))
        assertEquals(clean, ask.ask.clientName)
        val mirroring = assertIs<StreamUiState.Mirroring>(
            Reducers.stream(ReceiverState.Mirroring(hostile, VideoCodec.H264, 1920, 1080), settings, app),
        )
        assertEquals(clean, mirroring.mirroring.clientName)
        val lost = assertIs<StreamUiState.Lost>(
            Reducers.stream(ReceiverState.ConnectionLost(hostile, StopReason.CONN_RESET), settings, app),
        )
        assertEquals(clean, lost.lost.clientName)
        val audio = assertIs<StreamUiState.Audio>(
            Reducers.stream(ReceiverState.AudioOnly(hostile, metadata = null, coverArt = null), settings, app),
        )
        assertEquals(clean, audio.audio.clientName)
    }
}
