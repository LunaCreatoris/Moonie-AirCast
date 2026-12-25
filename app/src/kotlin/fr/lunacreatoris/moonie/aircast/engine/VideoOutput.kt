package fr.lunacreatoris.moonie.aircast.engine

import android.view.Surface

/** Where the decoded video goes: the mirror activity hands its surface over, and takes it back (null) on destroy. */
interface VideoOutput {
    fun setSurface(surface: Surface?)
}
