package fr.lunacreatoris.moonie.aircast.probe

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.util.Log
import fr.lunacreatoris.moonie.aircast.AppGraph

/**
 * Answers the device tooling's probe:
 * `am broadcast -a fr.lunacreatoris.moonie.aircast.action.PROBE -p fr.lunacreatoris.moonie.aircast -f 32 --es nonce <hex>`
 * with exactly one Info line under the tag [TAG], holding the single-line JSON of [ProbeReport].
 */
class ProbeReceiver : BroadcastReceiver() {
    override fun onReceive(
        context: Context,
        intent: Intent,
    ) {
        if (intent.action != ACTION) return
        val nonce = intent.getStringExtra(EXTRA_NONCE).orEmpty()
        Log.i(TAG, ProbeReport.build(context, nonce, AppGraph.nativeApi))
    }

    companion object {
        const val ACTION = "fr.lunacreatoris.moonie.aircast.action.PROBE"
        const val EXTRA_NONCE = "nonce"
        const val TAG = "AircastProbe"
    }
}
