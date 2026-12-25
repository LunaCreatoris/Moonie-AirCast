package fr.lunacreatoris.moonie.aircast.core

/**
 * A device identifier: for a client, the id it pairs with; for the receiver, a locally administered MAC
 * address ("aa:bb:cc:dd:ee:ff") kept by the platform.
 */
@JvmInline
value class DeviceId(val value: String) {
    override fun toString(): String = value
}

/** A client that paired. Times are seconds since the Unix epoch; [expiresAtEpochS] is null for never. */
data class PairedDevice(
    val id: DeviceId,
    val name: String,
    val pairedAtEpochS: Long,
    val expiresAtEpochS: Long?,
    val blocked: Boolean,
)
