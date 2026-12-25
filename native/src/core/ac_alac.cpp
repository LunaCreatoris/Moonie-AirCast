/*
 * Moonie AirCast: the ALAC decoder of the core (see ac_alac.h).
 *
 * Apple's decoder trusts its input: a partial-frame length it reads from the stream sizes its writes, its bit
 * reader never checks the end of the buffer, and a few header fields are used as shift counts. This wrapper keeps
 * all of that safe without changing the vendored sources:
 *   - the configuration is validated, and handed to the decoder as a canonical 24-byte cookie;
 *   - each frame is walked up to its first audio element with a bounds-checked reader, mirroring the decoder's
 *     own parsing, and rejected unless that element is one Apple's decoder handles safely (see check_element);
 *   - the frame is copied into a zero-padded buffer larger than the furthest the decoder can read past the end
 *     of a frame whose header passed those checks.
 * The decoder is built without exceptions or RTTI and placed in malloc'd memory, so it needs no C++ runtime.
 */
#include "ac_alac.h"

#include <new>
#include <stdlib.h>
#include <string.h>

#include "ALACBitUtilities.h"
#include "ALACDecoder.h"

namespace {

/* Element tags of an ALAC frame (ALACBitUtilities.h). */
enum {
    TAG_SCE = 0,
    TAG_CPE = 1,
    TAG_CCE = 2,
    TAG_LFE = 3,
    TAG_DSE = 4,
    TAG_PCE = 5,
    TAG_FIL = 6,
    TAG_END = 7
};

/* Bytes of header a frame may carry on top of its samples (element headers, coefficients, fill elements). */
const size_t kHeaderSlack = 1024;

/* Zero bytes kept after a frame copy, on top of a second frame length (see ac_alac_decode). */
const size_t kPadSlack = 64;

/* A bounds-checked MSB-first bit reader over one frame. */
struct bit_reader {
    const uint8_t *data;
    size_t bits;
    size_t pos;
    bool over;
};

uint32_t read_bits(bit_reader *r, unsigned n) {
    if (r->over || r->pos > r->bits || n > r->bits - r->pos) {
        r->over = true;
        return 0;
    }
    uint32_t v = 0;
    for (unsigned i = 0; i < n; i++) {
        size_t p = r->pos + i;
        v = (v << 1) | (uint32_t)((r->data[p >> 3] >> (7 - (p & 7))) & 1u);
    }
    r->pos += n;
    return v;
}

void skip_bits(bit_reader *r, size_t n) {
    if (r->over || r->pos > r->bits || n > r->bits - r->pos) {
        r->over = true;
        return;
    }
    r->pos += n;
}

/*
 * Checks one SCE or CPE element header (the reader stands just after its 3-bit tag), as Apple's decoder reads it
 * for 16-bit audio. Accepts only what the decoder handles without undefined behaviour or out-of-bounds access:
 * no shifted-off bytes, a partial frame length within the configured frame length, prediction mode 0, a
 * denominator shift of at least 1, a mix shift below 32, and for an uncompressed frame enough bits for every
 * sample. *samples gets the frame count of the element.
 */
bool check_element(bit_reader *r, uint32_t frame_length, unsigned channels, uint32_t *samples) {
    (void)read_bits(r, 4); /* element instance tag */
    if (read_bits(r, 12) != 0) {
        return false;
    }
    uint32_t header = read_bits(r, 4);
    bool partial = (header >> 3) != 0;
    uint32_t bytes_shifted = (header >> 1) & 3u;
    bool escape = (header & 1u) != 0;
    if (bytes_shifted != 0) {
        return false;
    }
    uint32_t n = frame_length;
    if (partial) {
        n = read_bits(r, 16) << 16;
        n |= read_bits(r, 16);
        if (n == 0 || n > frame_length) {
            return false;
        }
    }
    if (r->over) {
        return false;
    }
    if (escape) {
        /* Uncompressed: 16 bits per sample and channel, read without bounds checks by the decoder. */
        size_t need = (size_t)n * 16u * channels;
        if (need > r->bits - r->pos) {
            return false;
        }
    } else {
        uint32_t mix_bits = read_bits(r, 8);
        uint32_t mix_res = read_bits(r, 8);
        if (channels == 2 && mix_res != 0 && mix_bits >= 32) {
            return false;
        }
        for (unsigned c = 0; c < channels; c++) {
            uint32_t mode = read_bits(r, 8);
            uint32_t den_shift = mode & 0xfu;
            uint32_t coefs = read_bits(r, 8) & 0x1fu;
            if ((mode >> 4) != 0 || den_shift == 0) {
                return false;
            }
            skip_bits(r, (size_t)coefs * 16u);
        }
        if (r->over || r->pos >= r->bits) {
            return false;
        }
    }
    *samples = n;
    return true;
}

/*
 * Walks a frame the way Apple's decoder does, skipping fill and data stream elements, up to its first audio
 * element, which must match the channel count (one CPE for stereo, one SCE or LFE for mono: the decoder stops
 * after it). *samples gets the frames it holds.
 */
bool check_frame(const uint8_t *in, size_t len, uint32_t frame_length, unsigned channels, uint32_t *samples) {
    bit_reader r = {in, len * 8u, 0, false};
    for (;;) {
        if ((r.pos >> 3) >= len) {
            return false;
        }
        uint32_t tag = read_bits(&r, 3);
        switch (tag) {
        case TAG_SCE:
        case TAG_LFE:
            return channels == 1 && check_element(&r, frame_length, channels, samples);
        case TAG_CPE:
            return channels == 2 && check_element(&r, frame_length, channels, samples);
        case TAG_FIL: {
            uint32_t count = read_bits(&r, 4);
            if (count == 15) {
                count += read_bits(&r, 8) - 1;
            }
            skip_bits(&r, (size_t)count * 8u);
            break;
        }
        case TAG_DSE: {
            (void)read_bits(&r, 4);
            bool align = read_bits(&r, 1) != 0;
            uint32_t count = read_bits(&r, 8);
            if (count == 255) {
                count += read_bits(&r, 8);
            }
            if (align && (r.pos & 7u) != 0) {
                skip_bits(&r, 8u - (r.pos & 7u));
            }
            skip_bits(&r, (size_t)count * 8u);
            break;
        }
        default: /* CCE, PCE: unsupported by the decoder; END: no audio */
            return false;
        }
        if (r.over) {
            return false;
        }
    }
}

uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

void config_to_cookie(const ac_alac_config *c, uint8_t out[AC_ALAC_COOKIE_SIZE]) {
    put_be32(out, c->frame_length);
    out[4] = c->compatible_version;
    out[5] = c->bit_depth;
    out[6] = c->pb;
    out[7] = c->mb;
    out[8] = c->kb;
    out[9] = c->channels;
    out[10] = (uint8_t)(c->max_run >> 8);
    out[11] = (uint8_t)c->max_run;
    put_be32(out + 12, c->max_frame_bytes);
    put_be32(out + 16, c->avg_bit_rate);
    put_be32(out + 20, c->sample_rate);
}

void cookie_to_config(const uint8_t *p, ac_alac_config *c) {
    c->frame_length = be32(p);
    c->compatible_version = p[4];
    c->bit_depth = p[5];
    c->pb = p[6];
    c->mb = p[7];
    c->kb = p[8];
    c->channels = p[9];
    c->max_run = (uint16_t)(((uint32_t)p[10] << 8) | p[11]);
    c->max_frame_bytes = be32(p + 12);
    c->avg_bit_rate = be32(p + 16);
    c->sample_rate = be32(p + 20);
}

bool atom_is(const uint8_t *p, size_t len, const char *type) {
    return len >= 12 && memcmp(p + 4, type, 4) == 0;
}

/* The ALACSpecificConfig of a cookie, past its optional 'frma' and 'alac' atom headers (12 bytes each). */
bool parse_cookie(const uint8_t *cookie, size_t len, ac_alac_config *out) {
    if (atom_is(cookie, len, "frma")) {
        cookie += 12;
        len -= 12;
    }
    if (atom_is(cookie, len, "alac")) {
        cookie += 12;
        len -= 12;
    }
    if (len < AC_ALAC_COOKIE_SIZE) {
        return false;
    }
    cookie_to_config(cookie, out);
    return true;
}

/* The bounds this wrapper and Apple's decoder agree on (see check_element for the per-frame ones). */
bool config_supported(const ac_alac_config *c, uint32_t sample_rate, uint32_t channels) {
    return c->frame_length >= AC_ALAC_MIN_FRAME_LENGTH && c->frame_length <= AC_ALAC_MAX_FRAME_LENGTH
        && c->compatible_version == 0 && c->bit_depth == 16 && c->kb >= 1 && c->kb <= 14
        && (c->channels == 1 || c->channels == 2) && c->channels == channels && c->sample_rate != 0
        && c->sample_rate == sample_rate;
}

/* Parses a decimal number of at most max, then skips the spaces after it. */
bool parse_number(const char **s, uint32_t max, uint32_t *out) {
    const char *p = *s;
    if (*p < '0' || *p > '9') {
        return false;
    }
    uint64_t v = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10u + (uint64_t)(*p - '0');
        if (v > max) {
            return false;
        }
        p++;
    }
    if (*p != '\0' && *p != ' ' && *p != '\t') {
        return false;
    }
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    *s = p;
    *out = (uint32_t)v;
    return true;
}

int port_open(void *ctx, int32_t codec, const uint8_t *asc, size_t asc_len, uint32_t sample_rate,
              uint32_t channels) {
    if (codec != AC_AUDIO_ALAC) {
        return AC_ERR_UNSUPPORTED;
    }
    return ac_alac_open(static_cast<ac_alac *>(ctx), asc, asc_len, sample_rate, channels);
}

int port_decode(void *ctx, const uint8_t *in, size_t len, int16_t *pcm, size_t cap, size_t *frames) {
    return ac_alac_decode(static_cast<ac_alac *>(ctx), in, len, pcm, cap, frames);
}

void port_flush(void *ctx) {
    ac_alac_flush(static_cast<ac_alac *>(ctx));
}

void port_close(void *ctx) {
    ac_alac_close(static_cast<ac_alac *>(ctx));
}

} // namespace

struct ac_alac {
    bool open;
    ac_alac_config config;
    ALACDecoder *decoder; /* placement-new'd into malloc'd memory */
    size_t max_in;        /* largest frame accepted, in bytes */
    uint8_t *scratch;     /* frame copy, zero-padded: 2 * max_in + kPadSlack bytes */
    int16_t *pcm;         /* one decoded frame: frame_length * channels samples */
};

extern "C" {

ac_alac *ac_alac_create(void) {
    return static_cast<ac_alac *>(calloc(1, sizeof(ac_alac)));
}

void ac_alac_destroy(ac_alac *alac) {
    if (alac == NULL) {
        return;
    }
    ac_alac_close(alac);
    free(alac);
}

int ac_alac_open(ac_alac *alac, const uint8_t *cookie, size_t cookie_len, uint32_t sample_rate,
                 uint32_t channels) {
    if (alac == NULL || (cookie == NULL && cookie_len != 0)) {
        return AC_ERR_INVALID;
    }
    ac_alac_close(alac);

    ac_alac_config config;
    if (cookie == NULL) {
        memset(&config, 0, sizeof(config));
        config.frame_length = AC_ALAC_AIRPLAY_FRAME_LENGTH;
        config.bit_depth = 16;
        config.pb = 40;
        config.mb = 10;
        config.kb = 14;
        config.channels = (uint8_t)(channels <= 255 ? channels : 0);
        config.max_run = 255;
        config.sample_rate = sample_rate;
    } else if (!parse_cookie(cookie, cookie_len, &config)) {
        return AC_ERR_INVALID;
    }
    if (!config_supported(&config, sample_rate, channels)) {
        return AC_ERR_INVALID;
    }

    size_t max_in = (size_t)config.frame_length * config.channels * 2u + kHeaderSlack;
    void *decoder_memory = malloc(sizeof(ALACDecoder));
    uint8_t *scratch = static_cast<uint8_t *>(calloc(2u * max_in + kPadSlack, 1));
    int16_t *pcm = static_cast<int16_t *>(calloc((size_t)config.frame_length * config.channels, sizeof(int16_t)));
    if (decoder_memory == NULL || scratch == NULL || pcm == NULL) {
        free(decoder_memory);
        free(scratch);
        free(pcm);
        return AC_ERR_NOMEM;
    }
    ALACDecoder *decoder = new (decoder_memory) ALACDecoder();
    uint8_t canonical[AC_ALAC_COOKIE_SIZE];
    config_to_cookie(&config, canonical);
    int32_t status = decoder->Init(canonical, sizeof(canonical));
    /*
     * The decoder must read the cookie as written: a wrong byte order (EndianPortable.c only knows x86 by
     * itself, see native/cmake/alac.cmake) would leave it with another frame length than its buffers assume.
     */
    if (status == 0 && (decoder->mConfig.frameLength != config.frame_length
                        || decoder->mConfig.sampleRate != config.sample_rate
                        || decoder->mConfig.maxRun != config.max_run)) {
        status = kALAC_ParamError;
    }
    if (status != 0) {
        decoder->~ALACDecoder();
        free(decoder_memory);
        free(scratch);
        free(pcm);
        return status == kALAC_MemFullError ? AC_ERR_NOMEM : AC_ERR_INVALID;
    }

    alac->config = config;
    alac->decoder = decoder;
    alac->max_in = max_in;
    alac->scratch = scratch;
    alac->pcm = pcm;
    alac->open = true;
    return AC_OK;
}

int ac_alac_decode(ac_alac *alac, const uint8_t *in, size_t len, int16_t *pcm, size_t cap, size_t *frames) {
    if (frames != NULL) {
        *frames = 0;
    }
    if (alac == NULL || frames == NULL) {
        return AC_ERR_INVALID;
    }
    if (!alac->open) {
        return AC_ERR_STATE;
    }
    if (in == NULL || len == 0 || len > alac->max_in || (pcm == NULL && cap != 0)) {
        return AC_ERR_INVALID;
    }
    const unsigned channels = alac->config.channels;
    uint32_t samples = 0;
    if (!check_frame(in, len, alac->config.frame_length, channels, &samples)) {
        return AC_ERR_INVALID;
    }
    if (samples > cap) {
        return AC_ERR_INVALID;
    }

    /*
     * The decoder may read past the frame: about one more frame length per channel decoded (each channel's
     * entropy decoder is bounded by the frame size, counted from where it starts), plus a few bytes. The zero
     * padding after the copy covers it.
     */
    memcpy(alac->scratch, in, len);
    memset(alac->scratch + len, 0, len + kPadSlack);
    memset(alac->pcm, 0, (size_t)alac->config.frame_length * channels * sizeof(int16_t));

    BitBuffer bits;
    BitBufferInit(&bits, alac->scratch, (uint32_t)len);
    uint32_t out_frames = 0;
    int32_t status = alac->decoder->Decode(&bits, reinterpret_cast<uint8_t *>(alac->pcm),
                                           alac->config.frame_length, channels, &out_frames);
    if (status != 0 || out_frames != samples) {
        return AC_ERR_INVALID;
    }
    memcpy(pcm, alac->pcm, (size_t)samples * channels * sizeof(int16_t));
    *frames = samples;
    return AC_OK;
}

void ac_alac_flush(ac_alac *alac) {
    /* Every ALAC frame decodes on its own: there is no state to drop between frames. */
    (void)alac;
}

void ac_alac_close(ac_alac *alac) {
    if (alac == NULL || !alac->open) {
        return;
    }
    alac->decoder->~ALACDecoder();
    free(alac->decoder);
    free(alac->scratch);
    free(alac->pcm);
    alac->decoder = NULL;
    alac->scratch = NULL;
    alac->pcm = NULL;
    alac->max_in = 0;
    alac->open = false;
}

int ac_alac_get_config(const ac_alac *alac, ac_alac_config *out) {
    if (alac == NULL || out == NULL) {
        return AC_ERR_INVALID;
    }
    if (!alac->open) {
        return AC_ERR_STATE;
    }
    *out = alac->config;
    return AC_OK;
}

int ac_alac_cookie_from_fmtp(const char *fmtp, uint8_t cookie[AC_ALAC_COOKIE_SIZE]) {
    if (fmtp == NULL || cookie == NULL) {
        return AC_ERR_INVALID;
    }
    /* Payload type, then the eleven ALACSpecificConfig fields, each with the largest value its field holds. */
    static const uint32_t max[12] = {127u,  0xffffffffu, 255u, 255u, 255u,        255u,
                                     255u,  255u,        0xffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu};
    uint32_t v[12];
    const char *p = fmtp;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    for (size_t i = 0; i < 12; i++) {
        if (!parse_number(&p, max[i], &v[i])) {
            return AC_ERR_INVALID;
        }
    }
    if (*p != '\0') {
        return AC_ERR_INVALID;
    }
    ac_alac_config c;
    c.frame_length = v[1];
    c.compatible_version = (uint8_t)v[2];
    c.bit_depth = (uint8_t)v[3];
    c.pb = (uint8_t)v[4];
    c.mb = (uint8_t)v[5];
    c.kb = (uint8_t)v[6];
    c.channels = (uint8_t)v[7];
    c.max_run = (uint16_t)v[8];
    c.max_frame_bytes = v[9];
    c.avg_bit_rate = v[10];
    c.sample_rate = v[11];
    config_to_cookie(&c, cookie);
    return AC_OK;
}

void ac_alac_port(ac_alac *alac, ac_audio_decoder *port) {
    if (port == NULL) {
        return;
    }
    memset(port, 0, sizeof(*port));
    port->size = sizeof(*port);
    port->ctx = alac;
    port->open = port_open;
    port->decode = port_decode;
    port->flush = port_flush;
    port->close = port_close;
}

} // extern "C"
