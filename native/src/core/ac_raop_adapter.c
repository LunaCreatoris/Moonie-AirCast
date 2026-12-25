/* Moonie AirCast native core: UxPlay callbacks -> engine hooks. See ac_raop_adapter.h for the mapping. */
#include "ac_raop_adapter.h"

#include <string.h>

#include "logger.h"

int32_t ac_raop_log_level(int raop_level) {
    if (raop_level <= LOGGER_ERR) {
        return AC_LOG_ERROR;
    }
    if (raop_level == LOGGER_WARNING) {
        return AC_LOG_WARN;
    }
    if (raop_level <= LOGGER_INFO) {
        return AC_LOG_INFO; /* NOTICE and INFO */
    }
    return AC_LOG_DEBUG;
}

int32_t ac_raop_reset_kind(reset_type_t type) {
    switch (type) {
    case RESET_TYPE_NOHOLD: return AC_RESET_NOHOLD;
    case RESET_TYPE_RTP_SHUTDOWN: return AC_RESET_RTP_SHUTDOWN;
    case RESET_TYPE_RTP_TO_HLS_TEARDOWN: return AC_RESET_RTP_SHUTDOWN;
    case RESET_TYPE_HLS_SHUTDOWN:
    case RESET_TYPE_HLS_EOS:
    case RESET_TYPE_ON_VIDEO_PLAY: return AC_RESET_NONE;
    }
    return AC_RESET_RTP_SHUTDOWN; /* an unknown future type: clearing the mirror is the safe side */
}

static void cb_conn_init(void *cls) {
    ac_core_conn_init(cls);
}

static void cb_conn_destroy(void *cls) {
    ac_core_conn_destroy(cls);
}

static void cb_conn_reset(void *cls, int reason) {
    ac_core_conn_reset(cls, reason);
}

static void cb_conn_feedback(void *cls) {
    ac_core_conn_feedback(cls);
}

static void cb_video_reset(void *cls, reset_type_t type) {
    ac_core_reset(cls, (ac_reset_kind) ac_raop_reset_kind(type));
}

static void cb_mirror_video_running(void *cls, bool is_running) {
    ac_core_mirror_running(cls, is_running);
}

static int cb_video_set_codec(void *cls, video_codec_t codec) {
    int32_t c = codec == VIDEO_CODEC_H264 ? AC_CODEC_H264 : codec == VIDEO_CODEC_H265 ? AC_CODEC_H265 : 0;
    if (!c) {
        return -1;
    }
    return ac_core_video_codec(cls, c) == AC_OK ? 0 : -1;
}

static uint32_t to_dim(const float *v) {
    if (!v || !(*v > 0.0f) || *v > 65535.0f) {
        return 0;
    }
    return (uint32_t) (*v + 0.5f);
}

static void cb_video_report_size(void *cls, float *width_source, float *height_source, float *width,
                                 float *height) {
    uint32_t w = to_dim(width), h = to_dim(height);
    if (!w || !h) {
        w = to_dim(width_source);
        h = to_dim(height_source);
    }
    if (w && h) {
        ac_core_video_size(cls, w, h);
    }
}

static void cb_video_process(void *cls, raop_ntp_t *ntp, video_decode_struct *data) {
    (void) ntp;
    if (!data || !data->data || data->data_len <= 0) {
        return;
    }
    uint64_t t = data->ntp_time_local ? data->ntp_time_local : data->ntp_time_remote;
    ac_core_video_frame_timed(cls, data->data, (size_t) data->data_len, (int64_t) t, (int64_t) data->ntp_time_remote,
                              (int64_t) data->ntp_time_local);
}

static void cb_video_pause(void *cls) {
    ac_core_video_pause(cls);
}

static void cb_video_resume(void *cls) {
    ac_core_video_resume(cls);
}

/* Called on every connection close, not only the mirror's: never a reason to stop the stream (see the header). */
static void cb_video_flush(void *cls) {
    ac_core_video_flush(cls);
}

static void cb_report_client_request(void *cls, char *deviceid, char *model, char *name, const char *pk_str,
                                     bool *admit) {
    bool ok = ac_core_client_request(cls, deviceid, model, name, pk_str, admit ? *admit : false);
    if (admit) {
        *admit = ok;
    }
}

static void cb_display_pin(void *cls, char *pin) {
    (void) pin;
    ac_core_display_pin(cls);
}

static void cb_pin_entry_failed(void *cls) {
    ac_core_pin_entry_failed(cls);
}

static void cb_register_client(void *cls, const char *device_id, const char *pk_str, const char *name) {
    ac_core_register_client(cls, device_id, pk_str, name);
}

static bool cb_check_register(void *cls, const char *pk_str) {
    return ac_core_check_register(cls, pk_str);
}

static const char *cb_passwd(void *cls, int *len) {
    (void) cls;
    if (len) {
        *len = 0;
    }
    return NULL;
}

int32_t ac_raop_audio_codec(unsigned char ct) {
    switch (ct) {
    case 2: return AC_AUDIO_ALAC;
    case 4: return AC_AUDIO_AAC_LC;
    case 8: return AC_AUDIO_AAC_ELD;
    default: return 0;
    }
}

static void cb_audio_process(void *cls, raop_ntp_t *ntp, audio_decode_struct *data) {
    (void) ntp;
    if (!data || !data->data || data->data_len <= 0) {
        return;
    }
    ac_core_audio_packet(cls, ac_raop_audio_codec(data->ct), data->data, (size_t) data->data_len,
                         (int64_t) data->ntp_time_remote, (int64_t) data->ntp_time_local);
}

static void cb_audio_flush(void *cls) {
    ac_core_audio_flush(cls);
}

static double cb_audio_set_client_volume(void *cls) {
    return ac_core_audio_client_volume(cls);
}

static void cb_audio_set_volume(void *cls, float volume) {
    ac_core_audio_volume(cls, volume);
}

static void cb_audio_set_metadata(void *cls, const void *buffer, int buflen) {
    ac_core_audio_metadata(cls, buffer, buffer && buflen > 0 ? (size_t) buflen : 0);
}

static void cb_audio_set_coverart(void *cls, const void *buffer, int buflen) {
    ac_core_audio_cover(cls, buffer, buffer && buflen > 0 ? (size_t) buflen : 0);
}

/* UxPlay calls it on the TEARDOWN of the audio stream, after stopping it: the audio session ends. */
static void cb_audio_stop_coverart_rendering(void *cls) {
    ac_core_audio_stop(cls);
}

static void cb_audio_set_progress(void *cls, uint32_t *start, uint32_t *curr, uint32_t *end) {
    if (start && curr && end) {
        ac_core_audio_progress(cls, *start, *curr, *end);
    }
}

static void cb_audio_get_format(void *cls, unsigned char *ct, unsigned short *spf, bool *using_screen,
                                bool *is_media, uint64_t *audio_format) {
    (void) spf;
    (void) is_media;
    (void) audio_format;
    if (ct) {
        ac_core_audio_format(cls, ac_raop_audio_codec(*ct), using_screen ? *using_screen : false);
    }
}

/* This receiver takes no video a client sends: lib/ ignores the AirPlay video requests (raop_set_plist "hls" 0,
   and native/patches 0012 for every HTTP/1.1 one). The on_video_* callbacks stay NULL. */
void ac_raop_fill_callbacks(raop_callbacks_t *cb, ac_engine *engine) {
    memset(cb, 0, sizeof(*cb));
    cb->cls = engine;
    cb->audio_process = cb_audio_process;
    cb->video_process = cb_video_process;
    cb->video_pause = cb_video_pause;
    cb->video_resume = cb_video_resume;
    cb->conn_feedback = cb_conn_feedback;
    cb->conn_reset = cb_conn_reset;
    cb->video_reset = cb_video_reset;
    cb->conn_init = cb_conn_init;
    cb->conn_destroy = cb_conn_destroy;
    cb->audio_flush = cb_audio_flush;
    cb->video_flush = cb_video_flush;
    cb->audio_set_client_volume = cb_audio_set_client_volume;
    cb->audio_set_volume = cb_audio_set_volume;
    cb->audio_set_metadata = cb_audio_set_metadata;
    cb->audio_set_coverart = cb_audio_set_coverart;
    cb->audio_stop_coverart_rendering = cb_audio_stop_coverart_rendering;
    cb->audio_set_progress = cb_audio_set_progress;
    cb->audio_get_format = cb_audio_get_format;
    cb->video_report_size = cb_video_report_size;
    cb->mirror_video_running = cb_mirror_video_running;
    cb->report_client_request = cb_report_client_request;
    cb->display_pin = cb_display_pin;
    cb->pin_entry_failed = cb_pin_entry_failed;
    cb->register_client = cb_register_client;
    cb->check_register = cb_check_register;
    cb->passwd = cb_passwd;
    cb->video_set_codec = cb_video_set_codec;
}
