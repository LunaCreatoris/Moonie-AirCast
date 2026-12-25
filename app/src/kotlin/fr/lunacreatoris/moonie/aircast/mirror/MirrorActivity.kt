package fr.lunacreatoris.moonie.aircast.mirror

import android.content.Context
import android.os.Build
import android.os.Bundle
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.lifecycle.lifecycleScope
import fr.lunacreatoris.moonie.aircast.AppGraph
import fr.lunacreatoris.moonie.aircast.core.ReceiverEngine
import fr.lunacreatoris.moonie.aircast.core.ReceiverState
import fr.lunacreatoris.moonie.aircast.core.ui.AppInfo
import fr.lunacreatoris.moonie.aircast.diagnostics.PlatformInfo
import fr.lunacreatoris.moonie.aircast.engine.ScreenUnderPrompt
import fr.lunacreatoris.moonie.aircast.engine.StreamCounter
import fr.lunacreatoris.moonie.aircast.engine.VideoOutput
import fr.lunacreatoris.moonie.aircast.service.ReceiverService
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch
import java.io.File

/**
 * The app's one activity, opened from the TV's launcher or brought up by the receiver service when a client
 * connects. It hosts every screen ([ReceiverApp]) on the process's engine and stored settings, over a SurfaceView
 * whose surface goes to the engine (the mirror), fitted to the mirrored picture's shape on a black ground
 * ([MirrorVideo]). The screen stays on while a client mirrors.
 */
class MirrorActivity :
    ComponentActivity(),
    SurfaceHolder.Callback {
    private lateinit var engine: ReceiverEngine

    /** The mirror surface's view, under the screens. */
    internal lateinit var surfaceView: SurfaceView
        private set

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        AppGraph.refreshTvName(this)
        ReceiverService.start(this)
        engine = AppGraph.engine(this)
        val session = AppGraph.streamSession(this)
        val repository = AppGraph.settings(this)
        val context = applicationContext
        val deps =
            ReceiverAppDeps(
                engine = engine,
                settings = repository,
                toConfig = { AppGraph.config(context, it) },
                app = appInfo(this),
                tvName = AppGraph.tvName,
                clock = AppGraph.clock,
                platform = { PlatformInfo.read(context, AppGraph.logs.lines.value) },
                session = session,
                updates = AppGraph.updates(this),
            )

        surfaceView = SurfaceView(this).also { it.holder.addCallback(this) }
        setContent {
            // The stored screen border, followed live: a change moves the mirrored picture at once.
            val border by remember(repository) { repository.settings.map { it.screenBorderPermille } }
                .collectAsState(initial = 0)
            ReceiverApp(deps) {
                // The screen under any prompt: a question for a second client leaves the mirror's shape as it is.
                MirrorVideo(surfaceView, session.under, border)
            }
        }
        hideSystemBars()
        (engine as? StreamCounter)?.let { counter -> lifecycleScope.launch { counter.streams.collect { session.observeStream(it) } } }
        // A prompt for a second client (PIN, Ask) covers the stream without stopping it: the screen under the
        // prompt decides, so a mirror under a question keeps the screen on, and a stream that ends
        // under a kept PIN lets it go off. The process keeps that screen, so an activity created under a prompt
        // knows it too.
        (engine as? ScreenUnderPrompt)?.let { screen ->
            lifecycleScope.launch {
                screen.under.collect {
                    session.observeUnder(it)
                    keepScreenOnFor(session.under)
                }
            }
        }
        lifecycleScope.launch {
            engine.state.collect {
                session.observe(it)
                keepScreenOnFor(session.under)
            }
        }
    }

    override fun onResume() {
        super.onResume()
        // The user may have renamed the TV in Android's settings while away; the service applies a change.
        AppGraph.refreshTvName(this)
    }

    override fun onDestroy() {
        (engine as? VideoOutput)?.setSurface(null)
        super.onDestroy()
    }

    override fun surfaceCreated(holder: SurfaceHolder) {
        (engine as? VideoOutput)?.setSurface(holder.surface)
    }

    override fun surfaceChanged(
        holder: SurfaceHolder,
        format: Int,
        width: Int,
        height: Int,
    ) = Unit

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        (engine as? VideoOutput)?.setSurface(null)
    }

    /** Keeps the screen on while a mirror plays under any prompt. */
    private fun keepScreenOnFor(under: ReceiverState?) = keepScreenOn(under is ReceiverState.Mirroring)

    private fun keepScreenOn(on: Boolean) {
        if (on) {
            window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        } else {
            window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        }
    }

    private fun hideSystemBars() {
        window.insetsController?.let {
            it.hide(WindowInsets.Type.systemBars())
            it.systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
    }

    companion object {
        /** The app's version and the ABI it runs as (the folder its native library was installed from). */
        fun appInfo(context: Context): AppInfo {
            val version =
                runCatching { context.packageManager.getPackageInfo(context.packageName, 0).versionName }.getOrNull() ?: "unknown"
            val libDir = context.applicationInfo.nativeLibraryDir?.let { File(it).name }
            return AppInfo(version, abiOf(libDir, Build.SUPPORTED_ABIS.toList()))
        }

        /** The ABI name for an installed library folder ("arm64", "arm", "x86_64"), else the device's first ABI. */
        fun abiOf(
            libDir: String?,
            supported: List<String>,
        ): String =
            when (libDir) {
                "arm64" -> "arm64-v8a"
                "arm" -> "armeabi-v7a"
                "x86_64" -> "x86_64"
                "x86" -> "x86"
                else -> supported.firstOrNull() ?: "unknown"
            }
    }
}
