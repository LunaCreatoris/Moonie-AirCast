package fr.lunacreatoris.moonie.aircast.core

import fr.lunacreatoris.moonie.aircast.core.ui.AudioProgress
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotEquals
import kotlin.test.assertTrue

class ReceiverStateTest {
    private val client = ClientInfo("Phone", "iPhone16,1", DeviceId("aa:bb:cc:dd:ee:ff"))

    @Test
    fun `audio only states compare cover art by content`() {
        val metadata = AudioMetadata("Title", "Artist", "Album")
        assertEquals(
            ReceiverState.AudioOnly(client, metadata, byteArrayOf(1, 2, 3)),
            ReceiverState.AudioOnly(client, metadata, byteArrayOf(1, 2, 3)),
        )
        assertEquals(
            ReceiverState.AudioOnly(client, metadata, byteArrayOf(1, 2, 3)).hashCode(),
            ReceiverState.AudioOnly(client, metadata, byteArrayOf(1, 2, 3)).hashCode(),
        )
        assertNotEquals(
            ReceiverState.AudioOnly(client, metadata, byteArrayOf(1, 2, 3)),
            ReceiverState.AudioOnly(client, metadata, null),
        )
    }

    @Test
    fun `audio only states compare progress and pause`() {
        val progress = AudioProgress(1_000, 60_000)
        val playing = ReceiverState.AudioOnly(client, null, null, progress)
        assertEquals(playing, ReceiverState.AudioOnly(client, null, null, AudioProgress(1_000, 60_000)))
        assertEquals(playing.hashCode(), ReceiverState.AudioOnly(client, null, null, AudioProgress(1_000, 60_000)).hashCode())
        assertNotEquals(playing, ReceiverState.AudioOnly(client, null, null, AudioProgress(2_000, 60_000)))
        assertNotEquals(playing, ReceiverState.AudioOnly(client, null, null, progress, paused = true))
        assertNotEquals<ReceiverState>(playing, ReceiverState.AudioOnly(client, null, null))
        assertEquals(false, ReceiverState.AudioOnly(client, null, null).paused)
        assertEquals(null, ReceiverState.AudioOnly(client, null, null).progress)
        assertTrue("paused=true" in ReceiverState.AudioOnly(client, null, null, progress, paused = true).toString())
    }
}
