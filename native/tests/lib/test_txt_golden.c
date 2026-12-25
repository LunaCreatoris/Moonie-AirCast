/*
 * Moonie AirCast: golden test of the TXT records UxPlay's lib/dnssd.c publishes through the shim.
 *
 * lib/ builds the AirPlay and RAOP records with the shim's TXTRecord* calls and hands them to DNSServiceRegister.
 * The bytes the fake mDNS port receives are compared with goldens/<record>.txt: one line per entry, its bytes
 * in hex, then the entry as text after '#'. Only the hex counts. With AIRCAST_UPDATE_GOLDENS=1 in the
 * environment, the goldens are written instead (`just update-native-lib-goldens`): review the diff before
 * committing it.
 */
#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "aircast/dns_sd_shim.h"
#include "check.h"
#include "dnssd.h"
#include "fake_mdns.h"

#ifndef AIRCAST_GOLDEN_DIR
#error "AIRCAST_GOLDEN_DIR must name the goldens folder"
#endif

/* Fixed inputs: a locally administered device id, a fixed public key, a fixed name, a fixed port. */
static const char hw_addr[6] = {0x02, 0x00, 0x00, (char)0xAA, (char)0xBB, (char)0xCC};
static char pk[] = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
static const char name[] = "AirCast Test";
static const unsigned short http_port = 7000;

static int update_mode(void) {
    const char *update = getenv("AIRCAST_UPDATE_GOLDENS");
    return update != NULL && strcmp(update, "1") == 0;
}

static void write_golden(const char *path, const uint8_t *txt, size_t len) {
    FILE *out = fopen(path, "wb");
    if (out == NULL) {
        fprintf(stderr, "cannot write %s\n", path);
        check_failures++;
        return;
    }
    fprintf(out, "# TXT record in DNS wire format: one entry per line, hex bytes, then the entry as text.\n");
    size_t at = 0;
    while (at < len) {
        size_t entry = txt[at];
        for (size_t i = 0; i <= entry && at + i < len; i++) {
            fprintf(out, "%s%02x", i ? " " : "", txt[at + i]);
        }
        fprintf(out, "  # ");
        for (size_t i = 1; i <= entry && at + i < len; i++) {
            fputc(isprint(txt[at + i]) ? txt[at + i] : '.', out);
        }
        fputc('\n', out);
        at += 1 + entry;
    }
    fclose(out);
}

/* Reads the hex bytes of a golden file; returns the length, or -1. */
static long read_golden(const char *path, uint8_t *out, size_t capacity) {
    FILE *in = fopen(path, "rb");
    if (in == NULL) {
        return -1;
    }
    char line[2048];
    size_t len = 0;
    while (fgets(line, sizeof(line), in) != NULL) {
        char *comment = strchr(line, '#');
        if (comment != NULL) {
            *comment = '\0';
        }
        char *cursor = line;
        for (;;) {
            char *end = NULL;
            unsigned long byte = strtoul(cursor, &end, 16);
            if (end == cursor) {
                break;
            }
            if (byte > 0xFF || len == capacity) {
                fclose(in);
                return -1;
            }
            out[len++] = (uint8_t)byte;
            cursor = end;
        }
    }
    fclose(in);
    return (long)len;
}

static void check_golden(const char *record, const fake_mdns_service *service) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s.txt", AIRCAST_GOLDEN_DIR, record);
    if (service == NULL) {
        fprintf(stderr, "%s: nothing was registered\n", record);
        check_failures++;
        return;
    }
    if (update_mode()) {
        write_golden(path, service->txt, service->txt_len);
        fprintf(stderr, "wrote %s\n", path);
        return;
    }
    uint8_t expected[2048];
    long expected_len = read_golden(path, expected, sizeof(expected));
    if (expected_len < 0) {
        fprintf(stderr, "%s: golden missing or malformed\n", path);
        check_failures++;
        return;
    }
    if ((size_t)expected_len != service->txt_len || memcmp(expected, service->txt, service->txt_len) != 0) {
        fprintf(stderr, "%s: TXT bytes differ from %s (%zu bytes, golden %ld)\n", record, path, service->txt_len,
                expected_len);
        check_failures++;
    }
}

/* pin_pw as lib/ takes it: 0 open, 1 on-screen PIN. */
static void run_case(int pin_pw, const char *airplay_golden, const char *raop_golden) {
    fake_mdns fake;
    fake_mdns_init(&fake);
    CHECK_INT(ac_dns_sd_bind(&fake.port), AC_OK);

    int error = -1;
    dnssd_t *dnssd = dnssd_init(name, (int)strlen(name), hw_addr, (int)sizeof(hw_addr), &error,
                                (unsigned char)pin_pw);
    CHECK(dnssd != NULL);
    CHECK_INT(error, DNSSD_ERROR_NOERROR);
    if (dnssd == NULL) {
        fake_mdns_destroy(&fake);
        return;
    }
    dnssd_set_pk(dnssd, pk);
    CHECK_INT(dnssd_register_raop(dnssd, http_port), 0);
    CHECK_INT(dnssd_register_airplay(dnssd, http_port), 0);

    const fake_mdns_service *airplay = fake_mdns_find(&fake, "_airplay._tcp");
    const fake_mdns_service *raop = fake_mdns_find(&fake, "_raop._tcp");
    CHECK(airplay != NULL && raop != NULL);
    if (airplay != NULL && raop != NULL) {
        CHECK_STR(airplay->name, name);
        CHECK_STR(raop->name, "020000AABBCC@AirCast Test");
        CHECK_INT(airplay->port, http_port);
        CHECK_INT(raop->port, http_port);

        /* What GET /info serves as txtAirPlay / txtRAOP is the same record. */
        int len = 0;
        const char *bytes = dnssd_get_airplay_txt(dnssd, &len);
        CHECK_INT(len, airplay->txt_len);
        CHECK(memcmp(bytes, airplay->txt, airplay->txt_len) == 0);
        bytes = dnssd_get_raop_txt(dnssd, &len);
        CHECK_INT(len, raop->txt_len);
        CHECK(memcmp(bytes, raop->txt, raop->txt_len) == 0);
    }
    check_golden(airplay_golden, airplay);
    check_golden(raop_golden, raop);

    uint32_t airplay_token = airplay ? airplay->token : 0;
    uint32_t raop_token = raop ? raop->token : 0;
    dnssd_unregister_raop(dnssd);
    dnssd_unregister_airplay(dnssd);
    CHECK_INT(fake.unregistered_count, 2);
    CHECK_INT(fake.unregistered[0], raop_token);
    CHECK_INT(fake.unregistered[1], airplay_token);
    dnssd_destroy(dnssd);

    CHECK_INT(ac_dns_sd_bind(NULL), AC_OK);
    fake_mdns_destroy(&fake);
}

int main(void) {
    run_case(0, "airplay_open", "raop_open");
    run_case(1, "airplay_pin", "raop_pin");
    CHECK_DONE();
}
