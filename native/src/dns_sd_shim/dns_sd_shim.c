/*
 * Moonie AirCast: the seven DNS-SD calls of UxPlay's lib/dnssd.c, over the platform's ac_mdns_port.
 * See include/dns_sd.h for the API and include/aircast/dns_sd_shim.h for the binding.
 */
#include "dns_sd.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "aircast/dns_sd_shim.h"

/* Largest TXT record: its length is a uint16_t. */
#define TXT_MAX 0xFFFFu
/* Largest entry: one length byte prefixes it. */
#define TXT_ENTRY_MAX 255u
/* First allocation of a growing buffer. */
#define TXT_INITIAL_CAPACITY 256u

/* ---- Binding ---------------------------------------------------------------------------------------------- */

static pthread_mutex_t bind_lock = PTHREAD_MUTEX_INITIALIZER;
static const ac_mdns_port *bound_port;
static uint32_t next_token = 1;
static uint32_t last_token;

int ac_dns_sd_bind(const ac_mdns_port *port) {
    if (port != NULL &&
        (port->size < sizeof(ac_mdns_port) || port->register_service == NULL || port->unregister == NULL)) {
        return AC_ERR_INVALID;
    }
    pthread_mutex_lock(&bind_lock);
    bound_port = port;
    pthread_mutex_unlock(&bind_lock);
    return AC_OK;
}

uint32_t ac_dns_sd_last_token(void) {
    pthread_mutex_lock(&bind_lock);
    uint32_t token = last_token;
    pthread_mutex_unlock(&bind_lock);
    return token;
}

/* ---- Services --------------------------------------------------------------------------------------------- */

struct _DNSServiceRef_t {
    uint32_t token;
    const ac_mdns_port *port; /* the port the service was registered with, used to withdraw it */
};

/* Network to host byte order, without platform headers. */
static uint16_t port_to_host(uint16_t network_order) {
    const uint8_t *bytes = (const uint8_t *)&network_order;
    return (uint16_t)((bytes[0] << 8) | bytes[1]);
}

DNSServiceErrorType DNSSD_STDCALL DNSServiceRegister(DNSServiceRef *sdRef, DNSServiceFlags flags,
                                                     uint32_t interfaceIndex, const char *name,
                                                     const char *regtype, const char *domain, const char *host,
                                                     uint16_t port, uint16_t txtLen, const void *txtRecord,
                                                     DNSServiceRegisterReply callBack, void *context) {
    (void)callBack;
    (void)context;
    if (sdRef == NULL || name == NULL || regtype == NULL || (txtLen > 0 && txtRecord == NULL)) {
        return kDNSServiceErr_BadParam;
    }
    *sdRef = NULL;
    if (flags != 0 || interfaceIndex != 0 || (domain != NULL && domain[0] != '\0') || host != NULL) {
        return kDNSServiceErr_Unsupported;
    }
    DNSServiceRef ref = calloc(1, sizeof(*ref));
    if (ref == NULL) {
        return kDNSServiceErr_NoMemory;
    }

    pthread_mutex_lock(&bind_lock);
    const ac_mdns_port *mdns = bound_port;
    uint32_t token = 0;
    if (mdns != NULL) {
        token = next_token++;
        if (next_token == 0) {
            next_token = 1; /* 0 is never a token */
        }
    }
    pthread_mutex_unlock(&bind_lock);
    if (mdns == NULL) {
        free(ref);
        return kDNSServiceErr_ServiceNotRunning;
    }

    /* Called without the lock: the platform may block or call back into the engine. */
    int result = mdns->register_service(mdns->ctx, token, name, regtype, port_to_host(port),
                                        (const uint8_t *)txtRecord, txtLen);
    if (result != AC_OK) {
        free(ref);
        return result == AC_ERR_NOMEM ? kDNSServiceErr_NoMemory
               : result == AC_ERR_INVALID ? kDNSServiceErr_BadParam
                                          : kDNSServiceErr_Unknown;
    }
    ref->token = token;
    ref->port = mdns;
    pthread_mutex_lock(&bind_lock);
    last_token = token;
    pthread_mutex_unlock(&bind_lock);
    *sdRef = ref;
    return kDNSServiceErr_NoError;
}

void DNSSD_STDCALL DNSServiceRefDeallocate(DNSServiceRef sdRef) {
    if (sdRef == NULL) {
        return;
    }
    sdRef->port->unregister(sdRef->port->ctx, sdRef->token);
    free(sdRef);
}

/* ---- TXT records ------------------------------------------------------------------------------------------ */

/* What the shim keeps inside a TXTRecordRef. */
typedef struct txt_state {
    uint8_t *buf;
    uint16_t len;
    uint16_t cap;
    uint8_t owned; /* buf was allocated by the shim and may grow */
} txt_state;

_Static_assert(sizeof(txt_state) <= sizeof(TXTRecordRef), "txt_state must fit in a TXTRecordRef");

static txt_state txt_load(const TXTRecordRef *ref) {
    txt_state state;
    memcpy(&state, ref, sizeof(state));
    return state;
}

static void txt_store(TXTRecordRef *ref, const txt_state *state) {
    memcpy(ref, state, sizeof(*state));
}

void DNSSD_STDCALL TXTRecordCreate(TXTRecordRef *txtRecord, uint16_t bufferLen, void *buffer) {
    if (txtRecord == NULL) {
        return;
    }
    txt_state state = {0};
    if (buffer != NULL) {
        state.buf = buffer;
        state.cap = bufferLen;
    } else {
        state.owned = 1;
    }
    memset(txtRecord, 0, sizeof(*txtRecord));
    txt_store(txtRecord, &state);
}

void DNSSD_STDCALL TXTRecordDeallocate(TXTRecordRef *txtRecord) {
    if (txtRecord == NULL) {
        return;
    }
    txt_state state = txt_load(txtRecord);
    if (state.owned) {
        free(state.buf);
    }
    memset(txtRecord, 0, sizeof(*txtRecord));
}

static int key_is_valid(const char *key, size_t *key_len) {
    size_t len = 0;
    for (const unsigned char *c = (const unsigned char *)key; *c != '\0'; c++, len++) {
        if (*c < 0x20 || *c > 0x7E || *c == '=') {
            return 0;
        }
    }
    *key_len = len;
    return len > 0;
}

/* Index of the entry whose key matches (case-insensitive, as DNS-SD keys are), or -1. */
static long find_entry(const txt_state *state, const char *key, size_t key_len) {
    size_t at = 0;
    while (at < state->len) {
        size_t entry_len = state->buf[at];
        const uint8_t *entry = state->buf + at + 1;
        size_t name_len = 0;
        while (name_len < entry_len && entry[name_len] != '=') {
            name_len++;
        }
        if (name_len == key_len) {
            size_t i = 0;
            while (i < key_len) {
                unsigned char a = entry[i];
                unsigned char b = (unsigned char)key[i];
                if (a >= 'A' && a <= 'Z') a = (unsigned char)(a - 'A' + 'a');
                if (b >= 'A' && b <= 'Z') b = (unsigned char)(b - 'A' + 'a');
                if (a != b) break;
                i++;
            }
            if (i == key_len) {
                return (long)at;
            }
        }
        at += 1 + entry_len;
    }
    return -1;
}

DNSServiceErrorType DNSSD_STDCALL TXTRecordSetValue(TXTRecordRef *txtRecord, const char *key, uint8_t valueSize,
                                                    const void *value) {
    size_t key_len = 0;
    if (txtRecord == NULL || key == NULL || !key_is_valid(key, &key_len)) {
        return kDNSServiceErr_Invalid;
    }
    size_t entry_len = key_len + (value != NULL ? 1u + valueSize : 0u);
    if (entry_len > TXT_ENTRY_MAX) {
        return kDNSServiceErr_Invalid;
    }
    txt_state state = txt_load(txtRecord);

    /* The size checks come first, so that a failure leaves the record (and any old value) untouched. */
    long old = find_entry(&state, key, key_len);
    size_t old_size = old >= 0 ? 1u + state.buf[old] : 0u;
    size_t needed = (size_t)state.len - old_size + 1u + entry_len;
    if (needed > TXT_MAX) {
        return kDNSServiceErr_NoMemory;
    }
    if (needed > state.cap) {
        if (!state.owned) {
            return kDNSServiceErr_NoMemory;
        }
        size_t cap = state.cap > 0 ? state.cap : TXT_INITIAL_CAPACITY;
        while (cap < needed) {
            cap *= 2;
        }
        if (cap > TXT_MAX) {
            cap = TXT_MAX;
        }
        uint8_t *grown = realloc(state.buf, cap);
        if (grown == NULL) {
            return kDNSServiceErr_NoMemory;
        }
        state.buf = grown;
        state.cap = (uint16_t)cap;
    }

    /* Room is sure now: remove the old entry with that key, if any, then append the new one. */
    if (old >= 0) {
        memmove(state.buf + old, state.buf + old + old_size, state.len - (size_t)old - old_size);
        state.len = (uint16_t)(state.len - old_size);
    }

    uint8_t *out = state.buf + state.len;
    out[0] = (uint8_t)entry_len;
    memcpy(out + 1, key, key_len);
    if (value != NULL) {
        out[1 + key_len] = '=';
        if (valueSize > 0) {
            memcpy(out + 2 + key_len, value, valueSize);
        }
    }
    state.len = (uint16_t)needed;
    txt_store(txtRecord, &state);
    return kDNSServiceErr_NoError;
}

uint16_t DNSSD_STDCALL TXTRecordGetLength(const TXTRecordRef *txtRecord) {
    if (txtRecord == NULL) {
        return 0;
    }
    return txt_load(txtRecord).len;
}

const void *DNSSD_STDCALL TXTRecordGetBytesPtr(const TXTRecordRef *txtRecord) {
    if (txtRecord == NULL) {
        return NULL;
    }
    return txt_load(txtRecord).buf;
}
