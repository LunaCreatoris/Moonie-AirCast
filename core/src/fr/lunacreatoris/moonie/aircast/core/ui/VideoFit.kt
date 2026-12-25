package fr.lunacreatoris.moonie.aircast.core.ui

import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings

/** A rectangle in pixels, from the container's top left corner. */
data class PixelRect(
    val left: Int,
    val top: Int,
    val width: Int,
    val height: Int,
)

/**
 * Where a picture of [videoWidth] x [videoHeight] goes in a container of [containerWidth] x [containerHeight]
 * pixels: as large as it fits while keeping its shape, centered, so the rest shows black bars (on the sides for a
 * portrait picture on a wide screen, above and below for a picture wider than the screen).
 *
 * [margin] keeps that many pixels free on every side first (clamped to half the container's smaller side), for a
 * screen that crops its edges. A picture whose size is not known (a side at 0 or less) fills that area; an empty
 * container gives an empty rectangle. A side of the picture is never rounded down to nothing.
 */
fun fitRect(
    containerWidth: Int,
    containerHeight: Int,
    videoWidth: Int,
    videoHeight: Int,
    margin: Int = 0,
): PixelRect {
    if (containerWidth <= 0 || containerHeight <= 0) return PixelRect(0, 0, 0, 0)
    val inset = margin.coerceIn(0, minOf(containerWidth, containerHeight) / 2)
    val areaWidth = containerWidth - 2 * inset
    val areaHeight = containerHeight - 2 * inset
    if (areaWidth <= 0 || areaHeight <= 0) return PixelRect(inset + areaWidth / 2, inset + areaHeight / 2, 0, 0)
    if (videoWidth <= 0 || videoHeight <= 0) return PixelRect(inset, inset, areaWidth, areaHeight)
    // Products of two Ints fit in a Long: compare the shapes and scale without overflow.
    val wider = videoWidth.toLong() * areaHeight >= areaWidth.toLong() * videoHeight
    val width: Int
    val height: Int
    if (wider) {
        width = areaWidth
        height = scaled(areaWidth, videoHeight, videoWidth).coerceIn(1, areaHeight)
    } else {
        height = areaHeight
        width = scaled(areaHeight, videoWidth, videoHeight).coerceIn(1, areaWidth)
    }
    return PixelRect(inset + (areaWidth - width) / 2, inset + (areaHeight - height) / 2, width, height)
}

/**
 * The screen border in pixels for a screen of [width] x [height]: [permille] per mille of its shorter side, rounded
 * to the nearest pixel, the same on every side (so the picture keeps its shape). [permille] is clamped to
 * [ReceiverSettings.SCREEN_BORDER_RANGE_PERMILLE]; an empty screen has no border. It is the margin [fitRect] takes.
 */
fun borderMargin(
    width: Int,
    height: Int,
    permille: Int,
): Int {
    if (width <= 0 || height <= 0) return 0
    val share = permille.coerceIn(ReceiverSettings.SCREEN_BORDER_RANGE_PERMILLE)
    return scaled(minOf(width, height), share, PER_MILLE)
}

private const val PER_MILLE = 1000

/** [value] * [numerator] / [denominator], rounded to the nearest whole number (denominator > 0). */
private fun scaled(
    value: Int,
    numerator: Int,
    denominator: Int,
): Int = ((value.toLong() * numerator + denominator / 2) / denominator).toInt()
