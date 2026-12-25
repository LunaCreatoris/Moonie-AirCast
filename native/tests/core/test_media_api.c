/* The port contract in the engine: ports are copied as far as their size covers them, the optional ports are
 * validated, and the audio functions check their arguments. */
#define _GNU_SOURCE
#include <stdio.h>

#include "check.h"
#include "fakes.h"

static world g_w;
static ac_engine *g_e;

static ac_engine *create(const ac_ports *p) {
    ac_engine_options o;
    memset(&o, 0, sizeof(o));
    o.backend = &g_w.backend;
    o.clock = &g_w.clock;
    o.rng = &g_w.rng;
    o.no_ticker = true;
    return ac_create_ex(&g_w.config, p, &o);
}

/* A port struct whose bytes past `size` hold garbage: reading them would crash or misbehave. */
#define GARBAGE 0xAB
typedef union ports_buf {
    ac_ports p;
    unsigned char raw[sizeof(ac_ports)];
} ports_buf;
typedef union video_buf {
    ac_video_sink v;
    unsigned char raw[sizeof(ac_video_sink)];
} video_buf;
static int dec_open(void *ctx, int32_t codec, const uint8_t *asc, size_t len, uint32_t rate, uint32_t ch) {
    (void) ctx;
    (void) codec;
    (void) asc;
    (void) len;
    (void) rate;
    (void) ch;
    return AC_OK;
}
static int dec_decode(void *ctx, const uint8_t *in, size_t len, int16_t *pcm, size_t cap, size_t *frames) {
    (void) ctx;
    (void) in;
    (void) len;
    (void) pcm;
    (void) cap;
    *frames = 0;
    return AC_OK;
}
static void dec_void(void *ctx) {
    (void) ctx;
}
static int pcm_open(void *ctx, uint32_t rate, uint32_t ch, ac_pcm_pull_fn pull, void *pull_ctx) {
    (void) ctx;
    (void) rate;
    (void) ch;
    (void) pull;
    (void) pull_ctx;
    return AC_OK;
}
static int pcm_start(void *ctx) {
    (void) ctx;
    return AC_OK;
}
static void pcm_stats(void *ctx, ac_pcm_stats *out) {
    (void) ctx;
    (void) out;
}
static int video_timed(void *ctx, const ac_media_unit *unit) {
    (void) ctx;
    (void) unit;
    return AC_OK;
}

static ac_audio_decoder full_decoder(void) {
    ac_audio_decoder d;
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    d.open = dec_open;
    d.decode = dec_decode;
    d.flush = dec_void;
    d.close = dec_void;
    return d;
}

static ac_pcm_output full_pcm(void) {
    ac_pcm_output o;
    memset(&o, 0, sizeof(o));
    o.size = sizeof(o);
    o.open = pcm_open;
    o.start = pcm_start;
    o.stop = dec_void;
    o.close = dec_void;
    o.stats = pcm_stats;
    return o;
}

/* Every optional port member the engine may call. */
static const ac_optional k_optionals[] = {AC_OPT_VIDEO_SUBMIT_TIMED, AC_OPT_AUDIO_DECODER, AC_OPT_PCM,
                                          AC_OPT_PCM_STATS};
#define N_OPTIONALS (sizeof(k_optionals) / sizeof(k_optionals[0]))

static void check_none(ac_engine *e) {
    for (size_t i = 0; i < N_OPTIONALS; i++) {
        CHECK(!ac_engine_has(e, k_optionals[i]));
    }
}

/* A video sink without its last member, submit_timed. */
#define SHORT_VIDEO_SINK_SIZE offsetof(ac_video_sink, submit_timed)

static void port_copy_zeroes_what_the_source_lacks(void) {
    video_buf src;
    memset(&src, GARBAGE, sizeof(src));
    src.v.size = SHORT_VIDEO_SINK_SIZE;
    ac_video_sink dst;
    memset(&dst, 0x5A, sizeof(dst));
    ac_port_copy(&dst, sizeof(dst), &src, src.v.size);
    CHECK_INT(dst.size, sizeof(ac_video_sink));
    CHECK(dst.submit_timed == NULL);
    CHECK(memcmp((const unsigned char *) &dst + sizeof(uint32_t), src.raw + sizeof(uint32_t),
                 SHORT_VIDEO_SINK_SIZE - sizeof(uint32_t)) == 0);
    ac_port_copy(&dst, sizeof(dst), NULL, 0);
    CHECK_INT(dst.size, sizeof(ac_video_sink));
    CHECK(dst.configure == NULL && dst.submit_timed == NULL);
    /* A source larger than the engine knows (a newer header) is cut to what the engine knows. */
    unsigned char big[sizeof(ac_video_sink) + 32];
    memset(big, 0, sizeof(big));
    memcpy(big, &g_w.video, sizeof(ac_video_sink));
    ac_port_copy(&dst, sizeof(dst), big, (uint32_t) sizeof(big));
    CHECK_INT(dst.size, sizeof(ac_video_sink));
}

static void full_size_ports_are_used(void) {
    world_init(&g_w);
    ac_video_sink video = g_w.video;
    video.submit_timed = video_timed;
    ac_audio_decoder decoder = full_decoder();
    ac_pcm_output pcm = full_pcm();
    ac_ports p = g_w.ports;
    p.video = &video;
    p.audio_decoder = &decoder;
    p.pcm = &pcm;
    g_e = create(&p);
    CHECK(g_e != NULL);
    for (size_t i = 0; i < N_OPTIONALS; i++) {
        CHECK(ac_engine_has(g_e, k_optionals[i]));
    }
    world_done(&g_w, g_e);
}

static void null_members_are_absent(void) {
    world_init(&g_w);
    /* The fake ports are full size with every optional member NULL. */
    g_e = create(&g_w.ports);
    CHECK(g_e != NULL);
    check_none(g_e);
    CHECK(!ac_engine_has(NULL, AC_OPT_PCM));
    world_done(&g_w, g_e);

    world_init(&g_w);
    ac_pcm_output pcm = full_pcm();
    pcm.stats = NULL;
    ac_ports p = g_w.ports;
    p.pcm = &pcm;
    g_e = create(&p);
    CHECK(g_e != NULL);
    CHECK(ac_engine_has(g_e, AC_OPT_PCM) && !ac_engine_has(g_e, AC_OPT_PCM_STATS));
    CHECK(!ac_engine_has(g_e, AC_OPT_AUDIO_DECODER));
    world_done(&g_w, g_e);
}

static void bad_ports_are_refused(void) {
    world_init(&g_w);
    ac_ports p = g_w.ports;
    p.size = sizeof(ac_ports) - 1;
    CHECK(create(&p) == NULL);

    ac_video_sink small = g_w.video;
    small.size = sizeof(ac_video_sink) - 1;
    p = g_w.ports;
    p.video = &small;
    CHECK(create(&p) == NULL);

    ac_audio_decoder decoder = full_decoder();
    p = g_w.ports;
    p.audio_decoder = &decoder;
    decoder.size = sizeof(decoder) - 1;
    CHECK(create(&p) == NULL);
    decoder = full_decoder();
    decoder.decode = NULL;
    CHECK(create(&p) == NULL);

    ac_pcm_output pcm = full_pcm();
    p = g_w.ports;
    p.pcm = &pcm;
    pcm.size = sizeof(pcm) - 1;
    CHECK(create(&p) == NULL);
    pcm = full_pcm();
    pcm.start = NULL;
    CHECK(create(&p) == NULL);
    world_done(&g_w, NULL);
}

/* Argument checks, and the answers with no audio session (the engine's audio test covers the rest). */
static void audio_functions_check_their_arguments(void) {
    world_init(&g_w);
    g_e = create(&g_w.ports);
    CHECK(g_e != NULL);

    char title[16] = "x", artist[16] = "y", album[16] = "z";
    CHECK_INT(ac_audio_metadata(g_e, title, artist, album, sizeof(title)), 0); /* generation 0: nothing yet */
    CHECK_STR(title, "");
    CHECK_STR(artist, "");
    CHECK_STR(album, "");
    CHECK_INT(ac_audio_metadata(g_e, NULL, NULL, NULL, 0), 0);
    CHECK_INT(ac_audio_metadata(g_e, title, NULL, NULL, 0), AC_ERR_INVALID);
    CHECK_INT(ac_audio_metadata(NULL, title, artist, album, sizeof(title)), AC_ERR_INVALID);

    uint8_t art[4];
    size_t len = 99;
    CHECK_INT(ac_cover_art(g_e, art, sizeof(art), &len), AC_ERR_NOT_FOUND);
    CHECK_INT(len, 0);
    CHECK_INT(ac_cover_art(g_e, NULL, 0, &len), AC_ERR_NOT_FOUND);
    CHECK_INT(ac_cover_art(g_e, NULL, 4, &len), AC_ERR_INVALID);
    CHECK_INT(ac_cover_art(g_e, art, sizeof(art), NULL), AC_ERR_INVALID);
    CHECK_INT(ac_cover_art(NULL, art, sizeof(art), &len), AC_ERR_INVALID);

    ac_audio_stats stats;
    memset(&stats, 0, sizeof(stats));
    stats.size = sizeof(stats);
    CHECK_INT(ac_audio_stats_get(g_e, &stats), AC_ERR_NOT_FOUND); /* no audio plays */
    stats.size = sizeof(stats) - 1;
    CHECK_INT(ac_audio_stats_get(g_e, &stats), AC_ERR_INVALID);
    CHECK_INT(ac_audio_stats_get(NULL, &stats), AC_ERR_INVALID);
    CHECK_INT(ac_audio_stats_get(g_e, NULL), AC_ERR_INVALID);

    world_done(&g_w, g_e);
}

int main(int argc, char **argv) {
    static const test_case cases[] = {
        {"port_copy_zeroes_what_the_source_lacks", port_copy_zeroes_what_the_source_lacks},
        {"full_size_ports_are_used", full_size_ports_are_used},
        {"null_members_are_absent", null_members_are_absent},
        {"bad_ports_are_refused", bad_ports_are_refused},
        {"audio_functions_check_their_arguments", audio_functions_check_their_arguments},
        {NULL, NULL},
    };
    return run_cases(cases, argc, argv);
}
