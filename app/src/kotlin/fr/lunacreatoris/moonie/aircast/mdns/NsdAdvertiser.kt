package fr.lunacreatoris.moonie.aircast.mdns

import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.util.Log

/** Publishes the receiver's services over mDNS; the engine's ac_mdns_port goes through it. */
interface MdnsAdvertiser {
    /**
     * Starts publishing [name] of [regtype] ("_airplay._tcp") on [port] with the TXT record [txt] (DNS wire
     * format). Returns at once; [onResult] is called once, later, on any thread.
     */
    fun register(
        token: Int,
        name: String,
        regtype: String,
        port: Int,
        txt: ByteArray,
        onResult: (Boolean) -> Unit,
    )

    /** Withdraws the service of [token]; unknown tokens are ignored. */
    fun unregister(token: Int)

    /** Withdraws every service. */
    fun unregisterAll()
}

/** The part of NsdManager the advertiser uses, so that tests can stand in for it. */
interface NsdRegistrar {
    fun register(
        info: NsdServiceInfo,
        listener: NsdManager.RegistrationListener,
    )

    fun unregister(listener: NsdManager.RegistrationListener)
}

/** [NsdRegistrar] over the system NsdManager. */
class SystemNsdRegistrar(
    private val manager: NsdManager,
) : NsdRegistrar {
    override fun register(
        info: NsdServiceInfo,
        listener: NsdManager.RegistrationListener,
    ) = manager.registerService(info, NsdManager.PROTOCOL_DNS_SD, listener)

    override fun unregister(listener: NsdManager.RegistrationListener) = manager.unregisterService(listener)
}

/** [MdnsAdvertiser] over NsdManager. The Wi-Fi multicast lock is held by the service, not here. */
class NsdAdvertiser(
    private val registrar: NsdRegistrar,
) : MdnsAdvertiser {
    private val listeners = HashMap<Int, NsdManager.RegistrationListener>()

    override fun register(
        token: Int,
        name: String,
        regtype: String,
        port: Int,
        txt: ByteArray,
        onResult: (Boolean) -> Unit,
    ) {
        val info =
            try {
                serviceInfo(name, regtype, port, txt)
            } catch (e: IllegalArgumentException) {
                Log.e(TAG, "cannot publish $regtype: ${e.message}")
                onResult(false)
                return
            }
        val listener =
            object : NsdManager.RegistrationListener {
                override fun onServiceRegistered(info: NsdServiceInfo) {
                    Log.i(TAG, "published $regtype as ${info.serviceName}")
                    onResult(true)
                }

                override fun onRegistrationFailed(
                    info: NsdServiceInfo,
                    errorCode: Int,
                ) {
                    Log.e(TAG, "publishing $regtype failed: error $errorCode")
                    synchronized(listeners) { listeners.remove(token) }
                    onResult(false)
                }

                override fun onServiceUnregistered(info: NsdServiceInfo) {
                    Log.i(TAG, "withdrew $regtype")
                }

                override fun onUnregistrationFailed(
                    info: NsdServiceInfo,
                    errorCode: Int,
                ) {
                    Log.w(TAG, "withdrawing $regtype failed: error $errorCode")
                }
            }
        val previous = synchronized(listeners) { listeners.put(token, listener) }
        previous?.let { safeUnregister(it) }
        try {
            registrar.register(info, listener)
        } catch (e: RuntimeException) {
            Log.e(TAG, "cannot publish $regtype", e)
            synchronized(listeners) { listeners.remove(token) }
            onResult(false)
        }
    }

    override fun unregister(token: Int) {
        synchronized(listeners) { listeners.remove(token) }?.let { safeUnregister(it) }
    }

    override fun unregisterAll() {
        val all = synchronized(listeners) { listeners.values.toList().also { listeners.clear() } }
        all.forEach { safeUnregister(it) }
    }

    private fun safeUnregister(listener: NsdManager.RegistrationListener) {
        try {
            registrar.unregister(listener)
        } catch (e: IllegalArgumentException) {
            // Already unregistered (or never registered): nothing to withdraw.
        }
    }

    companion object {
        private const val TAG = "Aircast"

        /** The NsdServiceInfo for a service, its TXT record mapped by [TxtRecord]. */
        fun serviceInfo(
            name: String,
            regtype: String,
            port: Int,
            txt: ByteArray,
        ): NsdServiceInfo {
            require(port in 1..65535) { "port $port is out of range" }
            val attributes = TxtRecord.toAttributes(txt)
            return NsdServiceInfo().apply {
                serviceName = name
                serviceType = regtype
                setPort(port)
                attributes.forEach { (k, v) -> setAttribute(k, v) }
            }
        }
    }
}
