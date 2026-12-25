/* Moonie AirCast native core: DMAP metadata, cover image and progress. See ac_dmap.h. */
#include "ac_dmap.h"

#include <stdlib.h>
#include <string.h>

#include "aircast/aircast.h"

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) | ((uint32_t) p[2] << 8) | (uint32_t) p[3];
}

static bool tag_is(const uint8_t *p, const char *tag) {
    return memcmp(p, tag, 4) == 0;
}

static bool is_container(const uint8_t *tag) {
    static const char *const k_containers[] = {"mlit", "mlcl", "mdcl", "cmst", "mcon", "msrv"};
    for (size_t i = 0; i < sizeof(k_containers) / sizeof(k_containers[0]); i++) {
        if (tag_is(tag, k_containers[i])) {
            return true;
        }
    }
    return false;
}

/* Length of the valid UTF-8 sequence at s (n bytes available), or 0 when it is invalid. */
static size_t utf8_sequence(const uint8_t *s, size_t n) {
    uint8_t c = s[0];
    size_t len;
    uint32_t cp;
    if (c < 0x80) {
        return 1;
    } else if (c >= 0xC2 && c <= 0xDF) {
        len = 2;
        cp = c & 0x1F;
    } else if (c >= 0xE0 && c <= 0xEF) {
        len = 3;
        cp = c & 0x0F;
    } else if (c >= 0xF0 && c <= 0xF4) {
        len = 4;
        cp = c & 0x07;
    } else {
        return 0;
    }
    if (n < len) {
        return 0;
    }
    for (size_t i = 1; i < len; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            return 0;
        }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    if ((len == 3 && cp < 0x800) || (len == 4 && (cp < 0x10000 || cp > 0x10FFFF)) ||
        (cp >= 0xD800 && cp <= 0xDFFF)) {
        return 0;
    }
    return len;
}

/* Copies DMAP text into dst (cap bytes, NUL-terminated), cleaned up as ac_dmap_parse says. */
static void copy_text(char *dst, size_t cap, const uint8_t *src, size_t n) {
    static const uint8_t k_replacement[3] = {0xEF, 0xBF, 0xBD};
    size_t out = 0, i = 0;
    while (i < n && src[i] != 0) {
        size_t len = utf8_sequence(src + i, n - i);
        const uint8_t *piece = src + i;
        size_t piece_len = len;
        if (len == 0 || (len == 1 && (src[i] < 0x20 || src[i] == 0x7F))) {
            piece = k_replacement;
            piece_len = sizeof(k_replacement);
            len = 1;
        }
        if (out + piece_len + 1 > cap) {
            break;
        }
        memcpy(dst + out, piece, piece_len);
        out += piece_len;
        i += len;
    }
    dst[out] = '\0';
}

static int parse_items(const uint8_t *buf, size_t len, int depth, ac_track_meta *out) {
    if (depth > AC_DMAP_MAX_DEPTH) {
        return AC_ERR_INVALID;
    }
    size_t pos = 0;
    while (pos < len) {
        if (len - pos < 8) {
            return AC_ERR_INVALID;
        }
        const uint8_t *tag = buf + pos;
        size_t item_len = be32(buf + pos + 4);
        pos += 8;
        if (item_len > len - pos) {
            return AC_ERR_INVALID;
        }
        const uint8_t *data = buf + pos;
        if (is_container(tag)) {
            int rc = parse_items(data, item_len, depth + 1, out);
            if (rc != AC_OK) {
                return rc;
            }
        } else if (tag_is(tag, "minm")) {
            copy_text(out->title, sizeof(out->title), data, item_len);
        } else if (tag_is(tag, "asar")) {
            copy_text(out->artist, sizeof(out->artist), data, item_len);
        } else if (tag_is(tag, "asal")) {
            copy_text(out->album, sizeof(out->album), data, item_len);
        } else if (tag_is(tag, "astm") && item_len == 4) {
            out->duration_ms = be32(data);
        }
        pos += item_len;
    }
    return AC_OK;
}

static void meta_clear(ac_track_meta *out) {
    memset(out, 0, sizeof(*out));
    out->duration_ms = -1;
}

int ac_dmap_parse(const uint8_t *buf, size_t len, ac_track_meta *out) {
    meta_clear(out);
    if (len == 0) {
        return AC_OK;
    }
    if (buf == NULL) {
        return AC_ERR_INVALID;
    }
    int rc = parse_items(buf, len, 0, out);
    if (rc != AC_OK) {
        meta_clear(out);
    }
    return rc;
}

void ac_cover_init(ac_cover *cover) {
    memset(cover, 0, sizeof(*cover));
}

void ac_cover_free(ac_cover *cover) {
    free(cover->data);
    ac_cover_init(cover);
}

int ac_cover_set(ac_cover *cover, const uint8_t *data, size_t len) {
    if (len > AC_COVER_ART_MAX) {
        return AC_ERR_INVALID;
    }
    uint8_t *copy = NULL;
    if (data != NULL && len > 0) {
        copy = malloc(len);
        if (copy == NULL) {
            return AC_ERR_NOMEM;
        }
        memcpy(copy, data, len);
    } else {
        len = 0;
    }
    free(cover->data);
    cover->data = copy;
    cover->len = len;
    cover->generation = cover->generation == INT32_MAX ? 0 : cover->generation + 1;
    return AC_OK;
}

int32_t ac_cover_copy(const ac_cover *cover, uint8_t *out, size_t cap, size_t *len) {
    if (len) {
        *len = cover->len;
    }
    if (cover->data == NULL || cover->len == 0) {
        return AC_ERR_NOT_FOUND;
    }
    if (out == NULL || cap < cover->len) {
        return AC_ERR_INVALID;
    }
    memcpy(out, cover->data, cover->len);
    return cover->generation;
}

int ac_progress_set(ac_progress *out, uint32_t start, uint32_t current, uint32_t end, uint32_t sample_rate,
                    int64_t now_ns) {
    memset(out, 0, sizeof(*out));
    uint32_t duration = end - start;
    if (sample_rate == 0 || duration == 0) {
        return AC_ERR_INVALID;
    }
    uint32_t position = current - start;
    if (position > duration) {
        /* current before start (wrapped) or past the end: clamp to the nearest edge. */
        position = (position - duration < (uint32_t) (0u - position)) ? duration : 0;
    }
    out->known = true;
    out->position_ms = (int64_t) ((uint64_t) position * 1000u / sample_rate);
    out->duration_ms = (int64_t) ((uint64_t) duration * 1000u / sample_rate);
    out->set_ns = now_ns;
    return AC_OK;
}

int64_t ac_progress_position_ms(const ac_progress *progress, int64_t now_ns, bool playing) {
    if (!progress->known) {
        return -1;
    }
    int64_t pos = progress->position_ms;
    if (playing && now_ns > progress->set_ns) {
        pos += (now_ns - progress->set_ns) / 1000000;
    }
    return pos > progress->duration_ms ? progress->duration_ms : pos;
}

void ac_progress_rebase(ac_progress *progress, int64_t now_ns) {
    if (!progress->known) {
        return;
    }
    progress->position_ms = ac_progress_position_ms(progress, now_ns, true);
    progress->set_ns = now_ns;
}
