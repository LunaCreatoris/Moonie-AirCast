package fr.lunacreatoris.moonie.aircast.core.update

import fr.lunacreatoris.moonie.aircast.core.Clock
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.SettingsRepository
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsActions
import fr.lunacreatoris.moonie.aircast.core.ui.UpdateResult
import fr.lunacreatoris.moonie.aircast.core.ui.UpdateStatus
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.coroutines.CoroutineContext

/**
 * Runs the update check: the consent question's answer, the switch, the launch and timer checks, and Check now.
 * Every public call is made on one thread (the main thread in the app), which also runs [scope]; [fetch] moves
 * the network to its own thread and returns within its deadline, and the answer is read in [parsing] (a background
 * dispatcher in the app).
 *
 * Only one check runs at a time. An automatic check is silent: its result only updates [UpdateStatus.available].
 * A Check now shows its result in place, also when it joins an automatic check already running. The time of a
 * check is stored before the request goes out, and a failed write sends nothing (fail closed). Writes go to
 * [settings] directly, never through the engine, so a check never restarts the receiver.
 */
class UpdateController(
    private val settings: SettingsRepository,
    private val clock: Clock,
    private val version: String,
    private val scope: CoroutineScope,
    private val fetch: suspend () -> UpdateTransport,
    private val read: (ByteArray) -> ReleaseFields?,
    private val parsing: CoroutineContext,
    private val log: (String) -> Unit,
) {
    private val state = MutableStateFlow(UpdateStatus())

    /** Where the check stands, for Home's sign and Settings > About. */
    val status: StateFlow<UpdateStatus> = state.asStateFlow()

    private var launched = false
    private var running = false

    /** A Check now waits for the running check's result. */
    private var shownInPlace = false

    /** How many resets were made: a check started before the last one stops at its next step. */
    private var resets = 0

    /** The app started: checks once per instance, when the user said yes. Later calls do nothing. */
    fun launch() {
        if (launched) return
        launched = true
        start(UpdateTrigger.Launch)
    }

    /** The service's hourly timer: checks when a day has passed since the last check. */
    fun tick() = start(UpdateTrigger.Timer)

    /** Check now: runs whatever the switch says, and shows the result in place. */
    fun checkNow() {
        shownInPlace = true
        state.update { it.copy(checking = true, result = null) }
        start(UpdateTrigger.Manual)
    }

    /** The answer to the question: stores it, and checks at once on yes. */
    fun answer(enabled: Boolean) {
        scope.launch {
            if (!write { SettingsActions.answerUpdate(it, enabled) }) {
                log(NOT_WRITTEN)
            } else if (enabled) {
                start(UpdateTrigger.Launch)
            }
        }
    }

    /** The switch in Settings, which also answers the question; on, it checks when a check is due. */
    fun setEnabled(enabled: Boolean) {
        scope.launch {
            if (!write { SettingsActions.answerUpdate(it, enabled) }) {
                log(NOT_WRITTEN)
            } else if (enabled) {
                start(UpdateTrigger.Timer)
            }
        }
    }

    /** About is shown: the last result shown in place is cleared, unless a check is still running. */
    fun pageOpened() {
        state.update { if (it.checking) it else it.copy(result = null) }
    }

    /**
     * Reset was pressed: the version found and the result shown are forgotten, and a check under way sends nothing
     * more and drops what it finds, since the consent it ran under was cleared.
     */
    fun reset() {
        resets++
        shownInPlace = false
        state.value = UpdateStatus()
    }

    private fun start(trigger: UpdateTrigger) {
        if (running) return
        running = true
        scope.launch {
            try {
                check(trigger)
            } finally {
                running = false
            }
            // A Check now that came once this check had found nothing due still gets its own check.
            if (shownInPlace) start(UpdateTrigger.Manual)
        }
    }

    private suspend fun check(trigger: UpdateTrigger) {
        val epoch = resets
        val current = try {
            settings.settings.first()
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            // The scope has no handler: an exception left here would end the process.
            if (epoch == resets) finish(UpdateOutcome.Failed(NOT_READ_REASON))
            return
        }
        if (epoch != resets) return
        val now = clock.nowEpochMs()
        // A Check now that joined while the settings were read makes the check run, whatever triggered it.
        val due = shownInPlace ||
            UpdateCheck.isDue(trigger, current.updateCheckAsked, current.updateCheck, current.updateLastCheckEpochMs, now)
        if (!due) return
        if (!write { SettingsActions.stampUpdateCheck(it, now) }) {
            if (epoch == resets) finish(UpdateOutcome.Failed(NOT_WRITTEN_REASON))
            return
        }
        if (epoch != resets) return
        val answer = try {
            fetch()
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            // The class name only: a message may carry the address.
            UpdateTransport.Failure(e.javaClass.simpleName)
        }
        // The answer may be a mebibyte: it is decoded and parsed off the calling thread.
        val outcome = try {
            withContext(parsing) { UpdateCheck.outcome(answer, version, read) }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            UpdateOutcome.Failed("malformed answer")
        }
        if (epoch == resets) finish(outcome)
    }

    private fun finish(outcome: UpdateOutcome) {
        val result = when (outcome) {
            is UpdateOutcome.Newer -> {
                log("update check: version ${outcome.version} is available")
                UpdateResult.Newer
            }
            UpdateOutcome.Latest -> {
                log("update check: this is the latest version")
                UpdateResult.Latest
            }
            is UpdateOutcome.Failed -> {
                log("update check failed: ${outcome.reason}")
                UpdateResult.Failed
            }
        }
        val show = shownInPlace
        shownInPlace = false
        state.update {
            val available = when (outcome) {
                is UpdateOutcome.Newer -> outcome.version
                UpdateOutcome.Latest -> null
                // A failed check says nothing new: the version found before stays.
                is UpdateOutcome.Failed -> it.available
            }
            if (show) it.copy(checking = false, result = result, available = available) else it.copy(available = available)
        }
    }

    /** Applies [transform] to the stored settings; false when the write fails. */
    private suspend fun write(transform: (ReceiverSettings) -> ReceiverSettings): Boolean =
        try {
            settings.update(transform)
            true
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            false
        }

    private companion object {
        const val NOT_WRITTEN_REASON = "settings not written"
        const val NOT_READ_REASON = "settings not read"
        const val NOT_WRITTEN = "update check failed: $NOT_WRITTEN_REASON"
    }
}
