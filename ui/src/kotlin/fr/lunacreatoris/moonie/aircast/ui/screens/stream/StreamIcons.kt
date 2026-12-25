package fr.lunacreatoris.moonie.aircast.ui.screens.stream

/*
 * Path data of the stream screens' icons, in a 24 x 24 box, for LineIcon. They come from the approved mockups
 * (AudioOnly.dc.html); the mockups' circle elements are written here as the equivalent path commands, so one
 * stroked path draws each icon.
 */
internal object StreamIcons {
    /** The note of AirPlay audio (AudioOnly: the stems, then circles 6,18 r 3 and 18,16 r 3). */
    const val MUSIC = "M9 18V5l12-2v13" +
        "M3 18a3 3 0 1 0 6 0a3 3 0 1 0-6 0z" +
        "M15 16a3 3 0 1 0 6 0a3 3 0 1 0-6 0z"
}
