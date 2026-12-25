package fr.lunacreatoris.moonie.aircast.mirror

import android.view.SurfaceView
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.layout
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.viewinterop.AndroidView
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.ui.borderMargin
import fr.lunacreatoris.moonie.aircast.core.ui.fitRect

/**
 * The mirror's surface [view] on a black ground that fills the screen. While [stream] mirrors, the surface takes
 * the mirrored picture's shape, as large as it fits and centered ([fitRect]), so a phone in portrait shows black
 * bars on the sides instead of a stretched picture; the stream's size changes with each new configuration (the
 * phone turned), and the surface follows. Without a mirror the surface fills the screen.
 *
 * [borderPermille] is the screen border setting: the picture fits inside a band of that many per mille of the
 * screen's shorter side ([borderMargin]), on every side, for a TV that crops its edges; the black ground still
 * fills the screen. A new value moves the surface at once, while a mirror plays too.
 */
@Composable
internal fun MirrorVideo(
    view: SurfaceView,
    stream: ReceiverState?,
    borderPermille: Int = 0,
) {
    val mirror = stream as? ReceiverState.Mirroring
    Box(Modifier.fillMaxSize().background(Color.Black).testTag(ReceiverAppTags.MIRROR_GROUND)) {
        AndroidView(
            factory = { view },
            modifier = Modifier.fittedInBorder(mirror?.width ?: 0, mirror?.height ?: 0, borderPermille),
        )
    }
}

/** [fitted], with the margin worked out from the space given: [borderPermille] of its shorter side. */
internal fun Modifier.fittedInBorder(
    videoWidth: Int,
    videoHeight: Int,
    borderPermille: Int,
): Modifier =
    layout { measurable, constraints ->
        val width = if (constraints.hasBoundedWidth) constraints.maxWidth else 0
        val height = if (constraints.hasBoundedHeight) constraints.maxHeight else 0
        val rect = fitRect(width, height, videoWidth, videoHeight, borderMargin(width, height, borderPermille))
        val placeable = measurable.measure(Constraints.fixed(rect.width, rect.height))
        layout(width, height) { placeable.place(rect.left, rect.top) }
    }

/**
 * Places the content at [fitRect] of the space it is given, for a picture of [videoWidth] x [videoHeight]: the
 * mirror's surface keeps its picture's shape.
 */
internal fun Modifier.fitted(
    videoWidth: Int,
    videoHeight: Int,
    margin: Int,
): Modifier =
    layout { measurable, constraints ->
        val width = if (constraints.hasBoundedWidth) constraints.maxWidth else 0
        val height = if (constraints.hasBoundedHeight) constraints.maxHeight else 0
        val rect = fitRect(width, height, videoWidth, videoHeight, margin)
        val placeable = measurable.measure(Constraints.fixed(rect.width, rect.height))
        layout(width, height) { placeable.place(rect.left, rect.top) }
    }
