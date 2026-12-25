package fr.lunacreatoris.moonie.aircast

import android.content.Context
import android.hardware.display.DisplayManager
import android.net.ConnectivityManager
import android.net.nsd.NsdManager
import android.provider.Settings
import android.view.Display
import fr.lunacreatoris.moonie.aircast.core.Clock
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.ReceiverConfig
import fr.lunacreatoris.moonie.aircast.core.ReceiverEngine
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.SettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ui.LogLevel
import fr.lunacreatoris.moonie.aircast.core.update.UpdateController
import fr.lunacreatoris.moonie.aircast.core.update.UpdateTransport
import fr.lunacreatoris.moonie.aircast.diagnostics.LogRing
import fr.lunacreatoris.moonie.aircast.engine.ConfigFactory
import fr.lunacreatoris.moonie.aircast.engine.DeviceIdStore
import fr.lunacreatoris.moonie.aircast.engine.EngineEnvironment
import fr.lunacreatoris.moonie.aircast.engine.RealEngine
import fr.lunacreatoris.moonie.aircast.engine.ScreenUnderPrompt
import fr.lunacreatoris.moonie.aircast.engine.StreamCounter
import fr.lunacreatoris.moonie.aircast.mdns.NsdAdvertiser
import fr.lunacreatoris.moonie.aircast.mdns.SystemNsdRegistrar
import fr.lunacreatoris.moonie.aircast.mirror.StreamSession
import fr.lunacreatoris.moonie.aircast.nativebridge.JniNativeApi
import fr.lunacreatoris.moonie.aircast.nativebridge.NativeApi
import fr.lunacreatoris.moonie.aircast.settings.DataStoreSettingsRepository
import fr.lunacreatoris.moonie.aircast.update.ReleaseJson
import fr.lunacreatoris.moonie.aircast.update.UpdateFetcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import java.io.File
import java.net.Inet4Address

/**
 * The app's shared objects, made once per process. Tests replace the factories (or set [settingsRepository])
 * before the first use and call [reset] afterwards.
 */
object AppGraph {
    @Volatile var nativeApi: NativeApi = JniNativeApi

    /** The settings store, when a test gives one; otherwise [settings] opens the DataStore file once. */
    @Volatile var settingsRepository: SettingsRepository? = null

    @Volatile var engineFactory: (Context) -> ReceiverEngine = ::realEngine

    /** The time source of the screens and the log (a ManualClock in tests). */
    @Volatile var clock: Clock = Clock.System

    /** Set by the receiver service while it holds the Wi-Fi multicast lock. */
    @Volatile var multicastLockHeld: Boolean = false

    /** The recent log lines the Diagnostics screen lists. */
    @Volatile var logs: LogRing = LogRing()

    /** Reads the TV's own name (a fixed name in tests). */
    @Volatile var tvNameReader: (Context) -> String = TvName::read

    /** Makes the update check's request for the app's version (a fake or loopback request in tests). */
    @Volatile var updateFetch: (version: String) -> (suspend () -> UpdateTransport) = ::defaultUpdateFetch

    private val tvNameState = MutableStateFlow(ReceiverSettings.DEFAULT_NAME)

    /**
     * The TV's own name as last read by [refreshTvName]. The service applies every change to the engine, which
     * announces the new name over mDNS unless the user typed a name of its own.
     */
    val tvName: StateFlow<String> = tvNameState.asStateFlow()

    /** Reads the TV's name again (service start, activity resume): the user may have renamed the TV meanwhile. */
    fun refreshTvName(context: Context): String = tvNameReader(context.applicationContext).also { tvNameState.value = it }

    private var engine: ReceiverEngine? = null
    private var settingsScope: CoroutineScope? = null
    private var session: StreamSession? = null
    private var sessionScope: CoroutineScope? = null
    private var updates: UpdateController? = null
    private var updatesScope: CoroutineScope? = null

    /** The process's engine, made on first use. */
    @Synchronized
    fun engine(context: Context): ReceiverEngine = engine ?: engineFactory(context.applicationContext).also { engine = it }

    /**
     * The process's view of the stream that plays (see [StreamSession]), made on first use (main thread). It follows
     * the engine's state for as long as the process lives, activity or not, so an activity created later knows the
     * screen under a prompt and the session's mute, and never misses a session that ended meanwhile.
     */
    @Synchronized
    fun streamSession(context: Context): StreamSession =
        session ?: StreamSession().also { made ->
            session = made
            val engine = engine(context)
            val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate).also { sessionScope = it }
            scope.launch { engine.state.collect { made.observe(it) } }
            (engine as? StreamCounter)?.let { counter -> scope.launch { counter.streams.collect { made.observeStream(it) } } }
            (engine as? ScreenUnderPrompt)?.let { screen -> scope.launch { screen.under.collect { made.observeUnder(it) } } }
        }

    /**
     * The process's optional update check, made on first use (main thread). One per process, so a service started
     * again in the same process does not check again; its lines go to the Diagnostics log.
     */
    @Synchronized
    fun updates(context: Context): UpdateController =
        updates ?: run {
            val app = context.applicationContext
            val version = AndroidEnvironment(app).appVersion
            val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate).also { updatesScope = it }
            UpdateController(
                settings = settings(app),
                clock = clock,
                version = version,
                scope = scope,
                fetch = updateFetch(version),
                read = ReleaseJson::read,
                parsing = Dispatchers.Default,
                log = { logs.add(LogLevel.Info, it) },
            ).also { updates = it }
        }

    /**
     * The process's settings store: the DataStore file under filesDir, opened on first use (DataStore allows one
     * store per file per process), unless a test set [settingsRepository].
     */
    @Synchronized
    fun settings(context: Context): SettingsRepository =
        settingsRepository ?: run {
            val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO).also { settingsScope = it }
            DataStoreSettingsRepository.create(context.applicationContext, scope).also { settingsRepository = it }
        }

    /** Resolves [settings] into the engine's configuration on this device (the TV's name, its id, the display's size). */
    fun config(
        context: Context,
        settings: ReceiverSettings,
        tvName: String = this.tvName.value,
    ): ReceiverConfig = displaySize(context).let { (w, h) -> ConfigFactory.from(settings, deviceId(context), w, h, tvName) }

    /** The receiver's device id, kept under filesDir (see [DeviceIdStore]). */
    fun deviceId(context: Context): DeviceId = DeviceIdStore(File(context.filesDir, DeviceIdStore.FILE_NAME)).loadOrCreate()

    /** The default display's size in pixels, or 0 to 0 when unknown. */
    fun displaySize(context: Context): Pair<Int, Int> {
        val display = context.getSystemService(DisplayManager::class.java)?.getDisplay(Display.DEFAULT_DISPLAY)
        val mode = display?.mode ?: return 0 to 0
        return mode.physicalWidth to mode.physicalHeight
    }

    /** Drops the engine and the settings store and puts the defaults back (tests). */
    @Synchronized
    fun reset() {
        sessionScope?.cancel()
        sessionScope = null
        session = null
        updatesScope?.cancel()
        updatesScope = null
        updates = null
        updateFetch = ::defaultUpdateFetch
        (engine as? RealEngine)?.close()
        engine = null
        // Wait for the store to close, so that the next one may open the same file (one store per file).
        settingsScope?.let { scope -> runBlocking { scope.coroutineContext[Job]?.cancelAndJoin() } }
        settingsScope = null
        nativeApi = JniNativeApi
        settingsRepository = null
        engineFactory = ::realEngine
        clock = Clock.System
        multicastLockHeld = false
        logs = LogRing()
        tvNameReader = TvName::read
        tvNameState.value = ReceiverSettings.DEFAULT_NAME
    }

    private fun defaultUpdateFetch(version: String): suspend () -> UpdateTransport = UpdateFetcher(version = version)::fetch

    private fun realEngine(context: Context): ReceiverEngine {
        val nsd = context.getSystemService(NsdManager::class.java)
        return RealEngine(
            native = nativeApi,
            filesDir = context.filesDir.absolutePath,
            advertiser = NsdAdvertiser(SystemNsdRegistrar(nsd)),
            environment = AndroidEnvironment(context),
        )
    }
}

/** [EngineEnvironment] read from the system. */
class AndroidEnvironment(
    private val context: Context,
) : EngineEnvironment {
    override val appVersion: String by lazy {
        runCatching { context.packageManager.getPackageInfo(context.packageName, 0).versionName }.getOrNull() ?: "unknown"
    }

    override fun address(): String? {
        val cm = context.getSystemService(ConnectivityManager::class.java) ?: return null
        val links = cm.getLinkProperties(cm.activeNetwork) ?: return null
        return links.linkAddresses
            .map { it.address }
            .firstOrNull { it is Inet4Address && !it.isLoopbackAddress }
            ?.hostAddress
    }

    override fun multicastLockHeld(): Boolean = AppGraph.multicastLockHeld

    override fun overlayAllowed(): Boolean = Settings.canDrawOverlays(context)
}
