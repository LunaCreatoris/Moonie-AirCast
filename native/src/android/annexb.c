/* Annex B access unit helpers; see annexb.h. */
#include "annexb.h"

#include <string.h>

#include "aircast/aircast.h"

/* Finds the next start code (00 00 01) at or after pos; returns the index of the first payload byte or len. */
static size_t next_nal(const uint8_t *data, size_t len, size_t pos) {
    for (size_t i = pos; i + 2 < len; i++) {
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
            return i + 3;
        }
    }
    return len;
}

/* End of the NAL unit starting at payload: the start of the next start code (its zero prefix trimmed) or len. */
static size_t nal_end(const uint8_t *data, size_t len, size_t payload) {
    size_t next = next_nal(data, len, payload);
    if (next == len) {
        return len;
    }
    size_t end = next - 3;
    while (end > payload && data[end - 1] == 0) {
        end--;
    }
    return end;
}

static bool is_param(int32_t codec, uint8_t header) {
    if (codec == AC_CODEC_H265) {
        uint8_t type = (uint8_t)((header >> 1) & 0x3F);
        return type >= 32 && type <= 34;
    }
    uint8_t type = (uint8_t)(header & 0x1F);
    return type == 7 || type == 8;
}

static bool is_random_access(int32_t codec, uint8_t header) {
    if (codec == AC_CODEC_H265) {
        uint8_t type = (uint8_t)((header >> 1) & 0x3F);
        return type >= 16 && type <= 23;
    }
    return (header & 0x1F) == 5;
}

ac_annexb_info ac_annexb_scan(int32_t codec, const uint8_t *data, size_t len) {
    ac_annexb_info info = {false, false, 0};
    if (!data) {
        return info;
    }
    for (size_t p = next_nal(data, len, 0); p < len; p = next_nal(data, len, p)) {
        info.nal_count++;
        if (is_param(codec, data[p])) {
            info.has_params = true;
        }
        if (is_random_access(codec, data[p])) {
            info.has_random_access = true;
        }
    }
    return info;
}

size_t ac_annexb_extract_params(int32_t codec, const uint8_t *data, size_t len, uint8_t *out, size_t capacity) {
    static const uint8_t start_code[4] = {0, 0, 0, 1};
    size_t written = 0;
    if (!data || !out) {
        return 0;
    }
    for (size_t p = next_nal(data, len, 0); p < len; p = next_nal(data, len, p)) {
        if (!is_param(codec, data[p])) {
            continue;
        }
        size_t end = nal_end(data, len, p);
        size_t n = end - p;
        if (written + sizeof start_code + n > capacity) {
            return 0;
        }
        memcpy(out + written, start_code, sizeof start_code);
        memcpy(out + written + sizeof start_code, data + p, n);
        written += sizeof start_code + n;
    }
    return written;
}
