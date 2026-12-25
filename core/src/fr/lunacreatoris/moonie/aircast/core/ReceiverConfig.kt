package fr.lunacreatoris.moonie.aircast.core

/**
 * What the engine runs with: the user's settings resolved for this device (the display size replaces
 * [Resolution.MatchScreen], the device id is the platform's own).
 */
data class ReceiverConfig(
    val name: String,
    val deviceId: DeviceId,
    val access: AccessMode,
    val pairing: PairingExpiry,
    val takeover: Boolean,
    val maxWidth: Int,
    val maxHeight: Int,
    val maxFps: Int,
    val hevc: Boolean,
    val avOffsetMs: Int,
)
