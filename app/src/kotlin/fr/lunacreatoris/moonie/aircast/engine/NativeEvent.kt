package fr.lunacreatoris.moonie.aircast.engine

import fr.lunacreatoris.moonie.aircast.core.EventType

/** One ac_event as the JNI bridge delivers it (native/include/aircast/events.h says what each field holds). */
data class NativeEvent(
    val code: Int,
    val session: Int,
    val i0: Int,
    val i1: Int,
    val s0: String,
    val s1: String,
) {
    /** The event type, or null for a code this build does not know (a newer library). */
    val type: EventType? get() = EventType.fromCode(code)

    /** AC_EV_VIDEO_CONFIGURED: i1 packs width << 16 | height. */
    val width: Int get() = (i1 ushr 16) and 0xFFFF
    val height: Int get() = i1 and 0xFFFF

    /** AC_EV_PIN_SHOWN: i0 is the code, shown with its 4 digits ("0042"). */
    val pin: String get() = i0.coerceIn(0, 9999).toString().padStart(4, '0')
}
