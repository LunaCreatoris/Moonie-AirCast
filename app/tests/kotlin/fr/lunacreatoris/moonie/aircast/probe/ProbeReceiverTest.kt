package fr.lunacreatoris.moonie.aircast.probe

import android.app.Application
import android.content.Intent
import android.util.Log
import androidx.test.core.app.ApplicationProvider
import fr.lunacreatoris.moonie.aircast.AppGraph
import fr.lunacreatoris.moonie.aircast.testing.FakeNativeApi
import org.json.JSONObject
import org.junit.After
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.shadows.ShadowLog
import org.robolectric.shadows.ShadowSettings
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

@RunWith(RobolectricTestRunner::class)
class ProbeReceiverTest {
    private val app: Application = ApplicationProvider.getApplicationContext()
    private val native = FakeNativeApi()

    @Before
    fun setUp() {
        AppGraph.nativeApi = native
        ShadowLog.clear()
    }

    @After
    fun tearDown() = AppGraph.reset()

    private fun probe(nonce: String?): List<ShadowLog.LogItem> {
        val intent = Intent(ProbeReceiver.ACTION).setPackage(app.packageName)
        if (nonce != null) intent.putExtra(ProbeReceiver.EXTRA_NONCE, nonce)
        ProbeReceiver().onReceive(app, intent)
        return ShadowLog.getLogsForTag(ProbeReceiver.TAG)
    }

    @Test
    fun `one info line of single-line JSON with every required key`() {
        ShadowSettings.setCanDrawOverlays(true)
        val logs = probe("c0ffee12")
        assertEquals(1, logs.size)
        val line = logs.single()
        assertEquals(Log.INFO, line.type)
        assertFalse(line.msg.contains('\n'))
        val json = JSONObject(line.msg)
        listOf("probe", "nonce", "package", "versionName", "versionCode", "nativeVersion", "nativeAbi", "sdkInt", "overlayAllowed")
            .forEach { assertTrue(json.has(it), "missing $it") }
        listOf("supportedAbis", "decoders", "capabilities").forEach { assertTrue(json.has(it), "missing extra $it") }
        assertEquals(1, json.getInt("probe"))
        assertEquals("c0ffee12", json.getString("nonce"))
        assertEquals("fr.lunacreatoris.moonie.aircast", json.getString("package"))
        assertEquals(native.versionText, json.getString("nativeVersion"))
        assertEquals("arm64-v8a", json.getString("nativeAbi"))
        assertEquals(34, json.getInt("sdkInt"))
        assertEquals(true, json.getBoolean("overlayAllowed"))
        assertEquals("NERD_VIDEO", json.getJSONArray("capabilities").getString(0))
    }

    @Test
    fun `a library that does not load still answers, with null native fields`() {
        native.loads = false
        val json = JSONObject(probe("01").single().msg)
        assertTrue(json.isNull("nativeVersion"))
        assertTrue(json.isNull("nativeAbi"))
        assertTrue(json.has("nativeError"))
    }

    @Test
    fun `odd nonces are echoed safely on one line`() {
        val json = JSONObject(probe("a\nb\"c").single().msg)
        assertEquals("a\nb\"c", json.getString("nonce"))
        assertEquals("", JSONObject(probe(null).last().msg).getString("nonce"))
        assertEquals(64, JSONObject(probe("f".repeat(500)).last().msg).getString("nonce").length)
    }

    @Test
    fun `other actions are ignored`() {
        ProbeReceiver().onReceive(app, Intent("other"))
        assertTrue(ShadowLog.getLogsForTag(ProbeReceiver.TAG).isEmpty())
    }

    @Test
    fun `decoders are listed and cut to fit one logcat line`() {
        val decoders =
            (0 until 100).map {
                ProbeReport.Decoder("c2.vendor.decoder.number$it", "video/avc", it % 2 == 0, 3840, 2160, null)
            } + ProbeReport.Decoder("c2.android.aac.decoder", "audio/mp4a-latm", false, 0, 0, true)
        val text = ProbeReport.build(app, "n", native, decoders)
        assertTrue(text.length <= ProbeReport.MAX_LENGTH)
        val json = JSONObject(text)
        assertTrue(json.getBoolean("decodersTruncated"))
        val first = json.getJSONArray("decoders").getJSONObject(0)
        assertEquals("video/avc", first.getString("mime"))
        assertEquals(true, first.getBoolean("hw"))
        assertEquals(3840, first.getInt("maxW"))
        val small = JSONObject(ProbeReport.build(app, "n", native, decoders.takeLast(1)))
        assertFalse(small.has("decodersTruncated"))
        assertEquals(true, small.getJSONArray("decoders").getJSONObject(0).getBoolean("aacEld"))
    }

    @Test
    fun `the probe receiver is exported for its action`() {
        val receivers = app.packageManager.queryBroadcastReceivers(Intent(ProbeReceiver.ACTION).setPackage(app.packageName), 0)
        assertEquals(listOf(ProbeReceiver::class.java.name), receivers.map { it.activityInfo.name })
        assertTrue(receivers.single().activityInfo.exported)
    }
}
