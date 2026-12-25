package fr.lunacreatoris.moonie.aircast.engine

import kotlinx.coroutines.flow.StateFlow

/**
 * The engine's count of stream sessions, beside the frozen [fr.lunacreatoris.moonie.aircast.core.ReceiverEngine]
 * contract: the app's own engine gives it, a fake engine does not. The state alone cannot tell two sessions apart:
 * it is conflated (a stop and start, or a takeover, within one main-thread turn is never seen) and two phones of
 * the same name and model give equal states.
 */
internal interface StreamCounter {
    /**
     * Moves on by one each time a stream starts on a session that was not streaming (a client starts streaming from
     * no stream, or another client takes over), before that stream's state is published; 0 before the first one.
     * A resolution change and audio beside a mirror stay in the session.
     */
    val streams: StateFlow<Long>
}
