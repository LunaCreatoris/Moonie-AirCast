package fr.lunacreatoris.moonie.aircast

import android.content.Context
import android.os.Build
import android.provider.Settings

/** The TV's own name, as the user set it in Android's settings (Device name), or its model when it has none. */
object TvName {
    /** Reads the TV's name now; it changes whenever the user renames the TV. */
    fun read(context: Context): String = of(Settings.Global.getString(context.contentResolver, Settings.Global.DEVICE_NAME), Build.MODEL)

    /** The device name when it has one, else the model, else empty (the receiver then uses its last-resort name). */
    fun of(
        deviceName: String?,
        model: String?,
    ): String = deviceName?.trim()?.takeIf { it.isNotEmpty() } ?: model?.trim().orEmpty()
}
