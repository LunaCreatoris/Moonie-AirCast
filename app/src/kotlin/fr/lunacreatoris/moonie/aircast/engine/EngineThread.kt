package fr.lunacreatoris.moonie.aircast.engine

import java.util.concurrent.Executors
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.TimeUnit

/** A task that may still be cancelled. */
fun interface Cancellable {
    fun cancel()
}

/**
 * The single thread every engine call runs on. Native callbacks arrive on native threads and must never stop or
 * destroy the engine inline: they post here instead.
 */
interface EngineThread {
    fun post(task: () -> Unit)

    fun postDelayed(
        delayMs: Long,
        task: () -> Unit,
    ): Cancellable

    fun shutdown()
}

/** The real [EngineThread]: one named daemon thread. */
class ExecutorEngineThread(
    name: String = "aircast-engine",
) : EngineThread {
    private val executor: ScheduledExecutorService =
        Executors.newSingleThreadScheduledExecutor { r -> Thread(r, name).apply { isDaemon = true } }

    override fun post(task: () -> Unit) {
        if (!executor.isShutdown) executor.execute(task)
    }

    override fun postDelayed(
        delayMs: Long,
        task: () -> Unit,
    ): Cancellable {
        if (executor.isShutdown) return Cancellable {}
        val future = executor.schedule(task, delayMs, TimeUnit.MILLISECONDS)
        return Cancellable { future.cancel(false) }
    }

    override fun shutdown() {
        executor.shutdown()
    }
}
