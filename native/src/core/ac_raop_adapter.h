/*
 * Moonie AirCast native core: the adapter from UxPlay's raop_callbacks_t (lib/raop.h, v1.73.7) to the engine.
 *
 * Mapping (UxPlay callback -> engine):
 * "Clear" ends the video stream and the audio session, each with the reason given (each emits its STOPPED event
 * once per stream).
 *   conn_init, conn_destroy        -> connection count; the last one closing clears (CONN_DESTROY)
 *   conn_reset                     -> clear (CONN_RESET), then the connections are dropped
 *   video_reset                    -> ac_core_reset (see ac_internal.h): NOHOLD clear (TAKEOVER); RTP_SHUTDOWN
 *                                     and RTP_TO_HLS_TEARDOWN clear (VIDEO_RESET); the types of the videos a
 *                                     client sends (ON_VIDEO_PLAY, HLS_EOS, HLS_SHUTDOWN) nothing
 *   mirror_video_running false     -> clear video (MIRROR_STOPPED), and audio when it plays beside the mirror;
 *                                     true -> nothing
 *   video_set_codec H264, H265     -> video sink configure; UNKNOWN or a failure -> -1 (the lib drops the client)
 *   video_report_size              -> stream size (width, height; the source size when those are 0)
 *   video_process                  -> video sink submit (Annex B), pts = ntp_time_local, else ntp_time_remote;
 *                                     submit_timed with the media clock's present time while audio plays
 *   video_pause, video_resume      -> the watchdog waits while paused
 *   video_flush                    -> video sink flush while a stream is active: the render timeline only, the
 *                                     decoder and its references stay. UxPlay calls it on EVERY connection close
 *                                     (lib/raop.c conn_destroy), also another client's short one during a mirror,
 *                                     and its own renderer's flush does nothing. The stream ends through
 *                                     mirror_video_running false, video_reset, conn_reset or the last conn_destroy.
 *   report_client_request          -> admission (blocked, mode ASK through ac_policy); *admit on input says the
 *                                     connection proved a paired key (native/patches 0007), pk_str which key
 *                                     pair-verify proved (0009): a paired client is the one whose proved key is
 *                                     stored with the device id it claims; PIN mode admits only such a client, or
 *                                     one that just paired with the PIN
 *   display_pin                    -> PIN rules; the engine sets the lib's PIN itself (its own draw is ignored),
 *                                     only while the code is on screen (native/patches 0008: one entry per code)
 *   pin_entry_failed               -> PIN rules: a wrong code (counted towards the brake, CLIENT_REJECTED)
 *   register_client                -> paired client store add + CLIENT_PAIRED (another key for a stored device
 *                                     id only in PIN mode)
 *   check_register                 -> paired client store lookup by key (blocked, expired, check); not a use of
 *                                     the pairing, which SETUP with the key proved records
 *   passwd                         -> no password (len 0): access is controlled by PIN pairing
 *   conn_feedback                  -> the session is alive (video and audio watchdogs)
 *   audio_get_format               -> the stream's codec (ct 2 ALAC, 4 AAC-LC, 8 AAC-ELD) and mode (usingScreen)
 *   audio_process                  -> audio session: opened on the first unit, decoded, queued for the PCM output
 *                                     (ntp_time_remote and ntp_time_local go to the media clock)
 *   audio_flush                    -> the queued audio is forgotten; audio only, no unit after it: paused
 *   audio_set_volume               -> the core's gain (AirPlay dB); audio_set_client_volume returns the last one
 *   audio_set_metadata, audio_set_coverart, audio_set_progress -> track text, image and position (events)
 *   audio_stop_coverart_rendering  -> called on the audio stream's TEARDOWN: the audio session ends
 *                                     (MIRROR_STOPPED, the client ended it)
 *   on_video_*                     -> NULL: no video a client sends is received (lib/ ignores the requests)
 *   audio_remote_control_id, export_dacp -> NULL: no remote control
 */
#ifndef AIRCAST_CORE_RAOP_ADAPTER_H
#define AIRCAST_CORE_RAOP_ADAPTER_H

#include "ac_internal.h"
#include "raop.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Fills every callback this receiver uses (the others NULL), with cls = engine. */
void ac_raop_fill_callbacks(raop_callbacks_t *callbacks, ac_engine *engine);

/* The ac_log_level of a UxPlay logger level (LOGGER_EMERG..LOGGER_DEBUG_DATA). */
int32_t ac_raop_log_level(int raop_level);

/* The ac_audio_codec of a UxPlay audio compression type (raop_rtp ct), 0 when unknown. */
int32_t ac_raop_audio_codec(unsigned char ct);

/* The ac_reset_kind of a UxPlay reset type (an unknown one: AC_RESET_RTP_SHUTDOWN). */
int32_t ac_raop_reset_kind(reset_type_t type);

#ifdef __cplusplus
}
#endif

#endif /* AIRCAST_CORE_RAOP_ADAPTER_H */
