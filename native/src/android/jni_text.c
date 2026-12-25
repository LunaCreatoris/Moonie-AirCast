/* UTF-8 <-> UTF-16 for the JNI bridge; see jni_text.h. */
#include "jni_text.h"

#include <stdbool.h>

#define REPLACEMENT 0xFFFDu

/* Decodes one code point at in[*pos]; advances *pos past it (one byte on error) and returns it or U+FFFD. */
static uint32_t decode_utf8(const unsigned char *in, size_t len, size_t *pos) {
    unsigned char b = in[*pos];
    size_t need;
    uint32_t cp;
    uint32_t min;
    if (b < 0x80) {
        (*pos)++;
        return b;
    } else if ((b & 0xE0) == 0xC0) {
        need = 1;
        cp = b & 0x1Fu;
        min = 0x80;
    } else if ((b & 0xF0) == 0xE0) {
        need = 2;
        cp = b & 0x0Fu;
        min = 0x800;
    } else if ((b & 0xF8) == 0xF0) {
        need = 3;
        cp = b & 0x07u;
        min = 0x10000;
    } else {
        (*pos)++;
        return REPLACEMENT;
    }
    if (len - *pos - 1 < need) { /* the text ends inside the sequence */
        (*pos)++;
        return REPLACEMENT;
    }
    for (size_t i = 1; i <= need; i++) {
        unsigned char c = in[*pos + i];
        if ((c & 0xC0) != 0x80) {
            (*pos)++;
            return REPLACEMENT;
        }
        cp = (cp << 6) | (c & 0x3Fu);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        (*pos)++;
        return REPLACEMENT;
    }
    *pos += need + 1;
    return cp;
}

size_t ac_utf8_to_utf16(const char *in, size_t len, uint16_t *out, size_t capacity) {
    const unsigned char *s = (const unsigned char *)in;
    size_t pos = 0;
    size_t units = 0;
    if (!in) {
        return 0;
    }
    bool full = false; /* once a unit does not fit, nothing more is written */
    while (pos < len) {
        uint32_t cp = decode_utf8(s, len, &pos);
        size_t n = cp >= 0x10000 ? 2 : 1;
        if (!full && out && units + n <= capacity) {
            if (n == 2) {
                cp -= 0x10000;
                out[units] = (uint16_t)(0xD800 + (cp >> 10));
                out[units + 1] = (uint16_t)(0xDC00 + (cp & 0x3FF));
            } else {
                out[units] = (uint16_t)cp;
            }
        } else {
            full = true;
        }
        units += n;
    }
    return units;
}

size_t ac_utf16_to_utf8(const uint16_t *in, size_t len, char *out, size_t capacity) {
    size_t written = 0;
    if (!out || capacity == 0) {
        return 0;
    }
    for (size_t i = 0; in && i < len; i++) {
        uint32_t cp = in[i];
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < len && in[i + 1] >= 0xDC00 && in[i + 1] <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (in[i + 1] - 0xDC00u);
            i++;
        } else if (cp >= 0xD800 && cp <= 0xDFFF) {
            cp = REPLACEMENT;
        }
        unsigned char buf[4];
        size_t n;
        if (cp < 0x80) {
            buf[0] = (unsigned char)cp;
            n = 1;
        } else if (cp < 0x800) {
            buf[0] = (unsigned char)(0xC0 | (cp >> 6));
            buf[1] = (unsigned char)(0x80 | (cp & 0x3F));
            n = 2;
        } else if (cp < 0x10000) {
            buf[0] = (unsigned char)(0xE0 | (cp >> 12));
            buf[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
            buf[2] = (unsigned char)(0x80 | (cp & 0x3F));
            n = 3;
        } else {
            buf[0] = (unsigned char)(0xF0 | (cp >> 18));
            buf[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
            buf[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
            buf[3] = (unsigned char)(0x80 | (cp & 0x3F));
            n = 4;
        }
        if (written + n + 1 > capacity) {
            break;
        }
        for (size_t k = 0; k < n; k++) {
            out[written + k] = (char)buf[k];
        }
        written += n;
    }
    out[written] = '\0';
    return written;
}
