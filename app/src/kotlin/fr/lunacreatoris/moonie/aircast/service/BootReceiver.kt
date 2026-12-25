package fr.lunacreatoris.moonie.aircast.service

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.util.Log
import fr.lunacreatoris.moonie.aircast.AppGraph
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking

/** Starts the receiver after the device boots, when the user left "start on boot" on. */
class BootReceiver : BroadcastReceiver() {
    override fun onReceive(
        context: Context,
        intent: Intent,
    ) {
        if (intent.action != Intent.ACTION_BOOT_COMPLETED) return
        // One read of the stored settings: short enough for a receiver's main-thread budget.
        val startOnBoot =
            runBlocking {
                AppGraph
                    .settings(context)
                    .settings
                    .first()
                    .startOnBoot
            }
        if (startOnBoot) {
            Log.i(TAG, "boot completed: starting the receiver")
            ReceiverService.start(context)
        } else {
            Log.i(TAG, "boot completed: start on boot is off")
        }
    }

    private companion object {
        const val TAG = "Aircast"
    }
}
