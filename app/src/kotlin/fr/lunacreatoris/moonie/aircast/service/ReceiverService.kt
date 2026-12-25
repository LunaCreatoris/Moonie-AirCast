package fr.lunacreatoris.moonie.aircast.service

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.net.wifi.WifiManager
import android.os.IBinder
import android.provider.Settings
import android.util.Log
import fr.lunacreatoris.moonie.aircast.AppGraph
import fr.lunacreatoris.moonie.aircast.R
import fr.lunacreatoris.moonie.aircast.core.EngineEvent
import fr.lunacreatoris.moonie.aircast.core.ReceiverEngine
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.update.UpdateCheck
import fr.lunacreatoris.moonie.aircast.diagnostics.EngineLog
import fr.lunacreatoris.moonie.aircast.mirror.MirrorActivity
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import fr.lunacreatoris.moonie.aircast.ui.R as UiR

/**
 * The receiver: a foreground service of type connectedDevice that holds the Wi-Fi multicast lock (mDNS needs
 * it), starts the engine with the stored settings, applies their changes, logs what happens for Diagnostics, and
 * brings the app's screen up when a client connects, asks for a PIN or an answer, or is braked (when the user
 * allows it and the app may draw over other apps). It also runs the optional update check's timer.
 */
class ReceiverService : Service() {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private var multicastLock: WifiManager.MulticastLock? = null
    private lateinit var engine: ReceiverEngine

    @Volatile private var settings = ReceiverSettings()

    override fun onCreate() {
        super.onCreate()
        startForeground(NOTIFICATION_ID, notification(), ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE)
        acquireMulticastLock()
        engine = AppGraph.engine(this)
        val repository = AppGraph.settings(this)
        val logs = AppGraph.logs
        AppGraph.refreshTvName(this)
        scope.launch {
            // The stored settings and the TV's own name make the engine's configuration: the first one starts the
            // engine, each change after it is applied (a renamed TV re-announces itself unless renamed here).
            var started = false
            combine(repository.settings, AppGraph.tvName) { stored, tvName ->
                settings = stored
                config(stored, tvName)
            }.distinctUntilChanged().collect {
                if (started) {
                    engine.apply(it)
                } else {
                    started = true
                    engine.start(it)
                }
            }
        }
        scope.launch {
            engine.events.collect {
                EngineLog.describe(it).let { (level, line) -> logs.add(level, line) }
                if (it is EngineEvent.ClientConnected) showMirror()
            }
        }
        scope.launch {
            engine.state.collect {
                EngineLog.describe(it)?.let { (level, line) -> logs.add(level, line) }
                if (it is ReceiverState.PinShown || it is ReceiverState.AskPending || it is ReceiverState.PinBraked) showMirror()
            }
        }
        // The optional update check: once when the process starts (nothing unless the user said yes), then on an
        // hourly monotonic timer that checks when a day has passed. The timer stops with the service.
        val updates = AppGraph.updates(this)
        updates.launch()
        scope.launch {
            while (isActive) {
                delay(UpdateCheck.TICK_MS)
                updates.tick()
            }
        }
        Log.i(TAG, "receiver service created")
    }

    override fun onStartCommand(
        intent: Intent?,
        flags: Int,
        startId: Int,
    ): Int {
        if (intent?.action == ACTION_STOP) {
            stopSelf()
            return START_NOT_STICKY
        }
        // Each start (the activity opening, boot) reads the TV's name again.
        AppGraph.refreshTvName(this)
        return START_STICKY
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onDestroy() {
        scope.cancel()
        if (::engine.isInitialized) engine.stop()
        releaseMulticastLock()
        stopForeground(STOP_FOREGROUND_REMOVE)
        Log.i(TAG, "receiver service destroyed")
        super.onDestroy()
    }

    private fun config(
        settings: ReceiverSettings,
        tvName: String,
    ) = AppGraph.config(this, settings, tvName)

    private fun showMirror() {
        if (!shouldShowMirror(settings.showOnConnect, Settings.canDrawOverlays(this))) return
        startActivity(
            Intent(this, MirrorActivity::class.java)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_SINGLE_TOP),
        )
    }

    private fun acquireMulticastLock() {
        val wifi = applicationContext.getSystemService(WifiManager::class.java)
        if (wifi == null) {
            Log.w(TAG, "no Wi-Fi service: mDNS may not be answered")
            return
        }
        multicastLock =
            wifi.createMulticastLock(LOCK_TAG).apply {
                setReferenceCounted(false)
                acquire()
            }
        AppGraph.multicastLockHeld = multicastLock?.isHeld == true
    }

    private fun releaseMulticastLock() {
        multicastLock?.takeIf { it.isHeld }?.release()
        multicastLock = null
        AppGraph.multicastLockHeld = false
    }

    private fun notification(): Notification {
        val manager = getSystemService(NotificationManager::class.java)
        manager?.createNotificationChannel(
            NotificationChannel(CHANNEL_ID, getString(R.string.notification_channel), NotificationManager.IMPORTANCE_LOW),
        )
        return Notification
            .Builder(this, CHANNEL_ID)
            .setSmallIcon(UiR.drawable.aircast_mark)
            .setContentTitle(getString(R.string.notification_title))
            .setContentText(getString(R.string.notification_text))
            .setOngoing(true)
            .build()
    }

    companion object {
        private const val TAG = "Aircast"
        private const val LOCK_TAG = "aircast-mdns"
        private const val CHANNEL_ID = "receiver"
        const val NOTIFICATION_ID = 1

        /** Stops the service. */
        const val ACTION_STOP = "fr.lunacreatoris.moonie.aircast.action.STOP"

        /** The mirror screen comes up on its own only when the user wants it and the system allows it. */
        fun shouldShowMirror(
            showOnConnect: Boolean,
            overlayAllowed: Boolean,
        ): Boolean = showOnConnect && overlayAllowed

        fun start(context: Context) {
            context.startForegroundService(Intent(context, ReceiverService::class.java))
        }

        fun stop(context: Context) {
            context.startService(Intent(context, ReceiverService::class.java).setAction(ACTION_STOP))
        }
    }
}
