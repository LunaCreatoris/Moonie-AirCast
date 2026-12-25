/* Moonie AirCast native core: the built-in paired client store. See ac_store_file.h. */
#define _GNU_SOURCE
#include "ac_store_file.h"

#include <errno.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ac_internal.h"

#define MAX_FILE_BYTES (1024 * 1024)

struct ac_file_store {
    ac_store port;
    pthread_mutex_t mu;
    char *path;
    ac_paired_device *items;
    size_t count;
};

/* ---- Encoding ----------------------------------------------------------------------------------------- */

static void write_escaped(FILE *f, const char *s) {
    for (; *s; s++) {
        switch (*s) {
        case '\\': fputs("\\\\", f); break;
        case '\t': fputs("\\t", f); break;
        case '\n': fputs("\\n", f); break;
        case '\r': fputs("\\r", f); break;
        default: fputc(*s, f); break;
        }
    }
}

/* Decodes field (len bytes) into dst of cap bytes. False on a bad escape, a raw CR or an overflow. */
static bool read_escaped(char *dst, size_t cap, const char *field, size_t len) {
    size_t out = 0;
    for (size_t i = 0; i < len; i++) {
        char c = field[i];
        if (c == '\\') {
            if (++i >= len) {
                return false;
            }
            switch (field[i]) {
            case '\\': c = '\\'; break;
            case 't': c = '\t'; break;
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            default: return false;
            }
        } else if (c == '\r') {
            return false; /* written escaped, so a raw one means the file was damaged (or converted to CRLF) */
        }
        if (out + 1 >= cap) {
            return false;
        }
        dst[out++] = c;
    }
    dst[out] = '\0';
    return true;
}

static bool read_int64(int64_t *out, const char *field, size_t len) {
    if (len == 0 || len > 20) {
        return false;
    }
    char buf[24];
    memcpy(buf, field, len);
    buf[len] = '\0';
    size_t i = buf[0] == '-' ? 1 : 0;
    if (buf[i] == '\0') {
        return false;
    }
    for (; buf[i]; i++) {
        if (buf[i] < '0' || buf[i] > '9') {
            return false;
        }
    }
    errno = 0;
    char *end = NULL;
    long long v = strtoll(buf, &end, 10);
    if (errno != 0 || *end != '\0') {
        return false;
    }
    *out = (int64_t) v;
    return true;
}

static bool valid_id(const char *s) {
    if (!s || !*s) {
        return false;
    }
    for (; *s; s++) {
        if ((unsigned char) *s < 0x21) {
            return false;
        }
    }
    return true;
}

/* Parses one record line (without its LF). */
static bool parse_record(ac_paired_device *d, const char *line, size_t len) {
    const char *fields[6];
    size_t lens[6];
    size_t n = 0;
    size_t start = 0;
    for (size_t i = 0; i <= len; i++) {
        if (i == len || line[i] == '\t') {
            if (n == 6) {
                return false;
            }
            fields[n] = line + start;
            lens[n] = i - start;
            n++;
            start = i + 1;
        }
    }
    if (n != 6) {
        return false;
    }
    memset(d, 0, sizeof(*d));
    d->size = sizeof(*d);
    int64_t blocked = 0;
    if (!read_escaped(d->device_id, sizeof(d->device_id), fields[0], lens[0]) ||
        !read_escaped(d->pubkey_b64, sizeof(d->pubkey_b64), fields[1], lens[1]) ||
        !read_escaped(d->name, sizeof(d->name), fields[2], lens[2]) || !read_int64(&d->paired_at, fields[3], lens[3]) ||
        !read_int64(&d->expires_at, fields[4], lens[4]) || !read_int64(&blocked, fields[5], lens[5])) {
        return false;
    }
    if (blocked != 0 && blocked != 1) {
        return false;
    }
    d->blocked = blocked == 1;
    return valid_id(d->device_id) && valid_id(d->pubkey_b64) && d->paired_at >= 0 && d->expires_at >= 0;
}

/* ---- File I/O ----------------------------------------------------------------------------------------- */

static int find_index(ac_file_store *s, const char *device_id) {
    for (size_t i = 0; i < s->count; i++) {
        if (strcmp(s->items[i].device_id, device_id) == 0) {
            return (int) i;
        }
    }
    return -1;
}

static char *path_with(const char *path, const char *suffix) {
    size_t a = strlen(path), b = strlen(suffix);
    char *p = malloc(a + b + 1);
    if (p) {
        memcpy(p, path, a);
        memcpy(p + a, suffix, b + 1);
    }
    return p;
}

/* Writes items to <path>.tmp, syncs it and renames it over <path>. */
static int save(ac_file_store *s, const ac_paired_device *items, size_t count) {
    char *tmp = path_with(s->path, ".tmp");
    if (!tmp) {
        return AC_ERR_NOMEM;
    }
    int rc = AC_ERR_IO;
    FILE *f = fopen(tmp, "wb");
    if (f) {
        fputs(AC_STORE_HEADER "\n", f);
        for (size_t i = 0; i < count; i++) {
            const ac_paired_device *d = &items[i];
            write_escaped(f, d->device_id);
            fputc('\t', f);
            write_escaped(f, d->pubkey_b64);
            fputc('\t', f);
            write_escaped(f, d->name);
            fprintf(f, "\t%" PRId64 "\t%" PRId64 "\t%d\n", d->paired_at, d->expires_at, d->blocked ? 1 : 0);
        }
        bool ok = fflush(f) == 0 && !ferror(f) && fsync(fileno(f)) == 0;
        ok = fclose(f) == 0 && ok;
        if (ok && rename(tmp, s->path) == 0) {
            rc = AC_OK;
        } else {
            remove(tmp);
        }
    }
    free(tmp);
    return rc;
}

static int append_item(ac_file_store *s, const ac_paired_device *d) {
    int i = find_index(s, d->device_id);
    if (i >= 0) {
        s->items[i] = *d; /* the last record for an id wins */
        return AC_OK;
    }
    if (s->count >= AC_STORE_MAX_DEVICES) {
        return AC_ERR_NOMEM;
    }
    ac_paired_device *grown = realloc(s->items, (s->count + 1) * sizeof(*grown));
    if (!grown) {
        return AC_ERR_NOMEM;
    }
    s->items = grown;
    s->items[s->count++] = *d;
    return AC_OK;
}

/* Loads the file. Returns AC_OK, AC_ERR_IO (corrupt) or AC_ERR_UNSUPPORTED (newer version). */
static int load(ac_file_store *s) {
    FILE *f = fopen(s->path, "rb");
    if (!f) {
        return AC_OK; /* no file yet: an empty store */
    }
    char *buf = malloc(MAX_FILE_BYTES + 1);
    if (!buf) {
        fclose(f);
        return AC_ERR_NOMEM;
    }
    size_t len = fread(buf, 1, MAX_FILE_BYTES + 1, f);
    bool read_error = ferror(f) != 0;
    fclose(f);
    if (read_error || len > MAX_FILE_BYTES) {
        free(buf);
        return AC_ERR_IO;
    }
    buf[len] = '\0';

    int status = AC_OK;
    const char *line = buf;
    const char *end = buf + len;
    bool header = true;
    while (line < end) {
        const char *nl = memchr(line, '\n', (size_t) (end - line));
        size_t line_len = nl ? (size_t) (nl - line) : (size_t) (end - line);
        if (!nl) {
            status = AC_ERR_IO; /* every line, the last one included, ends with LF */
        }
        if (header) {
            header = false;
            static const char prefix[] = "aircast-store ";
            if (line_len == strlen(AC_STORE_HEADER) && memcmp(line, AC_STORE_HEADER, line_len) == 0) {
                /* the version this build writes */
            } else if (line_len > sizeof(prefix) - 1 && memcmp(line, prefix, sizeof(prefix) - 1) == 0 &&
                       strspn(line + sizeof(prefix) - 1, "0123456789") == line_len - (sizeof(prefix) - 1)) {
                free(buf);
                return AC_ERR_UNSUPPORTED;
            } else {
                free(buf);
                return AC_ERR_IO;
            }
        } else if (line_len > 0) {
            ac_paired_device d;
            if (parse_record(&d, line, line_len)) {
                int rc = append_item(s, &d);
                if (rc != AC_OK) {
                    status = AC_ERR_IO;
                }
            } else {
                status = AC_ERR_IO;
            }
        }
        line += line_len + 1;
    }
    if (header) {
        status = AC_ERR_IO; /* an empty file has no header */
    }
    free(buf);
    return status;
}

/* ---- The ac_store port ---------------------------------------------------------------------------------- */

/* Applies a change through a copy, saves it, and keeps it only when the save worked. */
typedef int (*mutation)(ac_paired_device *items, size_t *count, const void *arg);

static int mutate(ac_file_store *s, mutation fn, const void *arg) {
    pthread_mutex_lock(&s->mu);
    ac_paired_device *copy = malloc((s->count + 1) * sizeof(*copy));
    if (!copy) {
        pthread_mutex_unlock(&s->mu);
        return AC_ERR_NOMEM;
    }
    if (s->count) {
        memcpy(copy, s->items, s->count * sizeof(*copy));
    }
    size_t count = s->count;
    int rc = fn(copy, &count, arg);
    if (rc == AC_OK) {
        rc = save(s, copy, count);
    }
    if (rc == AC_OK) {
        free(s->items);
        s->items = copy;
        s->count = count;
    } else {
        free(copy);
    }
    pthread_mutex_unlock(&s->mu);
    return rc;
}

static int index_in(const ac_paired_device *items, size_t count, const char *device_id) {
    for (size_t i = 0; i < count; i++) {
        if (strcmp(items[i].device_id, device_id) == 0) {
            return (int) i;
        }
    }
    return -1;
}

static int do_add(ac_paired_device *items, size_t *count, const void *arg) {
    const ac_paired_device *d = arg;
    int i = index_in(items, *count, d->device_id);
    if (i >= 0) {
        items[i] = *d;
        return AC_OK;
    }
    if (*count >= AC_STORE_MAX_DEVICES) {
        /*
         * Full: the pairings that expired before this one was paired give their places back. The new record's
         * paired_at is the store's only clock (the port carries no time). Blocked devices are kept: their record
         * is what keeps them out.
         */
        size_t kept = 0;
        for (size_t k = 0; k < *count; k++) {
            const ac_paired_device *old = &items[k];
            bool stale = !old->blocked && old->expires_at != 0 && old->expires_at <= d->paired_at;
            if (!stale) {
                items[kept++] = *old;
            }
        }
        *count = kept;
        if (*count >= AC_STORE_MAX_DEVICES) {
            return AC_ERR_NOMEM;
        }
    }
    items[(*count)++] = *d;
    return AC_OK;
}

static int do_remove(ac_paired_device *items, size_t *count, const void *arg) {
    int i = index_in(items, *count, arg);
    if (i < 0) {
        return AC_ERR_NOT_FOUND;
    }
    memmove(&items[i], &items[i + 1], (*count - (size_t) i - 1) * sizeof(*items));
    (*count)--;
    return AC_OK;
}

typedef struct block_arg {
    const char *device_id;
    bool blocked;
} block_arg;

static int do_block(ac_paired_device *items, size_t *count, const void *arg) {
    const block_arg *b = arg;
    int i = index_in(items, *count, b->device_id);
    if (i < 0) {
        return AC_ERR_NOT_FOUND;
    }
    items[i].blocked = b->blocked;
    return AC_OK;
}

static int port_check(void *ctx, const char *device_id, const char *pubkey_b64, int64_t now_s) {
    ac_file_store *s = ctx;
    if (!device_id || !pubkey_b64) {
        return AC_ERR_INVALID;
    }
    pthread_mutex_lock(&s->mu);
    int rc = AC_ERR_NOT_FOUND;
    int i = find_index(s, device_id);
    if (i >= 0) {
        const ac_paired_device *d = &s->items[i];
        bool expired = d->expires_at != 0 && now_s >= d->expires_at;
        if (strcmp(d->pubkey_b64, pubkey_b64) == 0 && !d->blocked && !expired) {
            rc = AC_OK;
        }
    }
    pthread_mutex_unlock(&s->mu);
    return rc;
}

static int port_add(void *ctx, const ac_paired_device *device) {
    if (!device || !valid_id(device->device_id) || !valid_id(device->pubkey_b64) ||
        !memchr(device->device_id, '\0', sizeof(device->device_id)) ||
        !memchr(device->pubkey_b64, '\0', sizeof(device->pubkey_b64)) ||
        !memchr(device->name, '\0', sizeof(device->name)) || device->paired_at < 0 || device->expires_at < 0) {
        return AC_ERR_INVALID;
    }
    ac_paired_device d = *device;
    d.size = sizeof(d);
    return mutate(ctx, do_add, &d);
}

/* The engine moves expires_at itself on each use (through add): touch only confirms that the device is known. */
static int port_touch(void *ctx, const char *device_id, int64_t now_s) {
    (void) now_s;
    ac_file_store *s = ctx;
    if (!device_id) {
        return AC_ERR_INVALID;
    }
    pthread_mutex_lock(&s->mu);
    int rc = find_index(s, device_id) >= 0 ? AC_OK : AC_ERR_NOT_FOUND;
    pthread_mutex_unlock(&s->mu);
    return rc;
}

static int port_list(void *ctx, ac_paired_device *out, size_t capacity, size_t *count) {
    ac_file_store *s = ctx;
    if (!count || (capacity > 0 && !out)) {
        return AC_ERR_INVALID;
    }
    pthread_mutex_lock(&s->mu);
    size_t n = s->count < capacity ? s->count : capacity;
    if (n) {
        memcpy(out, s->items, n * sizeof(*out));
    }
    *count = s->count;
    pthread_mutex_unlock(&s->mu);
    return AC_OK;
}

static int port_remove(void *ctx, const char *device_id) {
    if (!device_id) {
        return AC_ERR_INVALID;
    }
    return mutate(ctx, do_remove, device_id);
}

static int port_set_blocked(void *ctx, const char *device_id, bool blocked) {
    if (!device_id) {
        return AC_ERR_INVALID;
    }
    block_arg arg = {device_id, blocked};
    return mutate(ctx, do_block, &arg);
}

/* ---- Lifecycle ---------------------------------------------------------------------------------------- */

ac_file_store *ac_file_store_open(const char *path, int *status) {
    if (status) {
        *status = AC_OK;
    }
    if (!path || !*path) {
        return NULL;
    }
    ac_file_store *s = calloc(1, sizeof(*s));
    if (!s) {
        return NULL;
    }
    s->path = strdup(path);
    if (!s->path) {
        free(s);
        return NULL;
    }
    pthread_mutex_init(&s->mu, NULL);
    s->port.size = sizeof(s->port);
    s->port.ctx = s;
    s->port.check = port_check;
    s->port.add = port_add;
    s->port.touch = port_touch;
    s->port.list = port_list;
    s->port.remove = port_remove;
    s->port.set_blocked = port_set_blocked;

    int rc = load(s);
    if (rc == AC_ERR_NOMEM) {
        ac_file_store_close(s);
        return NULL;
    }
    if (rc != AC_OK) {
        /* Keep the unreadable file for inspection, then save what could be read. */
        char *aside = path_with(path, ".corrupt");
        if (aside) {
            rename(path, aside);
            free(aside);
        }
        save(s, s->items, s->count);
    }
    if (status) {
        *status = rc;
    }
    return s;
}

void ac_file_store_close(ac_file_store *s) {
    if (!s) {
        return;
    }
    pthread_mutex_destroy(&s->mu);
    free(s->items);
    free(s->path);
    free(s);
}

const ac_store *ac_file_store_port(ac_file_store *s) {
    return &s->port;
}
