/*
 * Moonie AirCast: unit tests of the dns_sd shim (TXT record building, registration over ac_mdns_port).
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "aircast/dns_sd_shim.h"
#include "check.h"
#include "dns_sd.h"
#include "fake_mdns.h"

/* Network byte order of a host port, without platform headers. */
static uint16_t to_network(uint16_t port) {
    uint16_t out;
    uint8_t *bytes = (uint8_t *)&out;
    bytes[0] = (uint8_t)(port >> 8);
    bytes[1] = (uint8_t)(port & 0xFF);
    return out;
}

static int txt_equals(const TXTRecordRef *txt, const char *expected, size_t expected_len) {
    return TXTRecordGetLength(txt) == expected_len &&
           (expected_len == 0 || memcmp(TXTRecordGetBytesPtr(txt), expected, expected_len) == 0);
}

static void test_txt_empty(void) {
    TXTRecordRef txt;
    TXTRecordCreate(&txt, 0, NULL);
    CHECK_INT(TXTRecordGetLength(&txt), 0);
    TXTRecordDeallocate(&txt);
}

static void test_txt_entries_in_order(void) {
    TXTRecordRef txt;
    TXTRecordCreate(&txt, 0, NULL);
    CHECK_INT(TXTRecordSetValue(&txt, "a", 1, "1"), kDNSServiceErr_NoError);
    CHECK_INT(TXTRecordSetValue(&txt, "bb", 3, "xyz"), kDNSServiceErr_NoError);
    CHECK(txt_equals(&txt, "\x03" "a=1" "\x06" "bb=xyz", 11));
    TXTRecordDeallocate(&txt);
}

static void test_txt_replace_moves_to_end(void) {
    /* lib/dnssd.c sets "sf" twice in the RAOP record: the second value wins and goes last, as with Apple's. */
    TXTRecordRef txt;
    TXTRecordCreate(&txt, 0, NULL);
    TXTRecordSetValue(&txt, "sf", 4, "0x8c");
    TXTRecordSetValue(&txt, "sr", 2, "44");
    TXTRecordSetValue(&txt, "SF", 3, "0x4");
    CHECK(txt_equals(&txt, "\x05" "sr=44" "\x06" "SF=0x4", 13));
    TXTRecordDeallocate(&txt);
}

static void test_txt_key_only_and_empty_value(void) {
    TXTRecordRef txt;
    TXTRecordCreate(&txt, 0, NULL);
    CHECK_INT(TXTRecordSetValue(&txt, "flag", 0, NULL), kDNSServiceErr_NoError);
    CHECK_INT(TXTRecordSetValue(&txt, "empty", 0, ""), kDNSServiceErr_NoError);
    CHECK(txt_equals(&txt, "\x04" "flag" "\x06" "empty=", 12));
    TXTRecordDeallocate(&txt);
}

static void test_txt_invalid_keys(void) {
    TXTRecordRef txt;
    TXTRecordCreate(&txt, 0, NULL);
    CHECK_INT(TXTRecordSetValue(&txt, "", 1, "x"), kDNSServiceErr_Invalid);
    CHECK_INT(TXTRecordSetValue(&txt, "a=b", 1, "x"), kDNSServiceErr_Invalid);
    CHECK_INT(TXTRecordSetValue(&txt, "tab\tkey", 1, "x"), kDNSServiceErr_Invalid);
    CHECK_INT(TXTRecordSetValue(&txt, "caf\xc3\xa9", 1, "x"), kDNSServiceErr_Invalid);
    CHECK_INT(TXTRecordSetValue(&txt, NULL, 1, "x"), kDNSServiceErr_Invalid);
    CHECK_INT(TXTRecordGetLength(&txt), 0);
    TXTRecordDeallocate(&txt);
}

static void test_txt_entry_limit(void) {
    char value[255];
    memset(value, 'v', sizeof(value));
    TXTRecordRef txt;
    TXTRecordCreate(&txt, 0, NULL);
    /* "k=" + 253 bytes = 255, the largest entry. */
    CHECK_INT(TXTRecordSetValue(&txt, "k", 253, value), kDNSServiceErr_NoError);
    CHECK_INT(TXTRecordGetLength(&txt), 256);
    CHECK_INT(TXTRecordSetValue(&txt, "kk", 253, value), kDNSServiceErr_Invalid);
    CHECK_INT(TXTRecordGetLength(&txt), 256);
    TXTRecordDeallocate(&txt);
}

static void test_txt_grows(void) {
    TXTRecordRef txt;
    TXTRecordCreate(&txt, 0, NULL);
    char key[8];
    char value[200];
    memset(value, 'x', sizeof(value));
    for (int i = 0; i < 40; i++) {
        snprintf(key, sizeof(key), "k%02d", i);
        CHECK_INT(TXTRecordSetValue(&txt, key, sizeof(value), value), kDNSServiceErr_NoError);
    }
    CHECK_INT(TXTRecordGetLength(&txt), 40 * (1 + 3 + 1 + 200));
    const uint8_t *bytes = TXTRecordGetBytesPtr(&txt);
    CHECK_INT(bytes[0], 204);
    CHECK(memcmp(bytes + 1 + 205 * 39, "k39=", 4) == 0);
    TXTRecordDeallocate(&txt);
}

static void test_txt_record_size_limit(void) {
    TXTRecordRef txt;
    TXTRecordCreate(&txt, 0, NULL);
    char key[8];
    char value[250];
    memset(value, 'x', sizeof(value));
    int added = 0;
    DNSServiceErrorType err = kDNSServiceErr_NoError;
    for (int i = 0; i < 300 && err == kDNSServiceErr_NoError; i++) {
        snprintf(key, sizeof(key), "k%03d", i);
        err = TXTRecordSetValue(&txt, key, 250, value);
        if (err == kDNSServiceErr_NoError) added++;
    }
    /* 256 bytes per entry: 255 entries fit in 65535 bytes, the 256th does not. */
    CHECK_INT(err, kDNSServiceErr_NoMemory);
    CHECK_INT(added, 255);
    CHECK_INT(TXTRecordGetLength(&txt), 255 * 256);
    TXTRecordDeallocate(&txt);
}

static void test_txt_caller_buffer(void) {
    uint8_t buffer[8];
    TXTRecordRef txt;
    TXTRecordCreate(&txt, sizeof(buffer), buffer);
    CHECK_INT(TXTRecordSetValue(&txt, "a", 1, "1"), kDNSServiceErr_NoError);
    CHECK_INT(TXTRecordSetValue(&txt, "b", 2, "22"), kDNSServiceErr_NoMemory);
    CHECK(TXTRecordGetBytesPtr(&txt) == buffer);
    CHECK(txt_equals(&txt, "\x03" "a=1", 4));
    TXTRecordDeallocate(&txt);
    CHECK(memcmp(buffer, "\x03" "a=1", 4) == 0);
}

static void test_register_unbound(void) {
    CHECK_INT(ac_dns_sd_bind(NULL), AC_OK);
    DNSServiceRef ref = (DNSServiceRef)(uintptr_t)1;
    CHECK_INT(DNSServiceRegister(&ref, 0, 0, "name", "_airplay._tcp", NULL, NULL, to_network(7000), 0, NULL,
                                 NULL, NULL),
              kDNSServiceErr_ServiceNotRunning);
    CHECK(ref == NULL);
}

static void test_bind_rejects_incomplete_port(void) {
    fake_mdns fake;
    fake_mdns_init(&fake);
    ac_mdns_port port = fake.port;
    port.unregister = NULL;
    CHECK_INT(ac_dns_sd_bind(&port), AC_ERR_INVALID);
    port = fake.port;
    port.size = 4;
    CHECK_INT(ac_dns_sd_bind(&port), AC_ERR_INVALID);
    fake_mdns_destroy(&fake);
}

static void test_register_forwards_to_port(void) {
    fake_mdns fake;
    fake_mdns_init(&fake);
    CHECK_INT(ac_dns_sd_bind(&fake.port), AC_OK);

    TXTRecordRef txt;
    TXTRecordCreate(&txt, 0, NULL);
    TXTRecordSetValue(&txt, "pw", 4, "true");
    DNSServiceRef first = NULL;
    DNSServiceRef second = NULL;
    CHECK_INT(DNSServiceRegister(&first, 0, 0, "Living room", "_airplay._tcp", NULL, NULL, to_network(7000),
                                 TXTRecordGetLength(&txt), TXTRecordGetBytesPtr(&txt), NULL, NULL),
              kDNSServiceErr_NoError);
    CHECK(first != NULL);
    uint32_t first_token = ac_dns_sd_last_token();
    CHECK_INT(DNSServiceRegister(&second, 0, 0, "AABB@Living room", "_raop._tcp", "", NULL, to_network(51234),
                                 0, NULL, NULL, NULL),
              kDNSServiceErr_NoError);
    uint32_t second_token = ac_dns_sd_last_token();
    CHECK(first_token != 0);
    CHECK_INT(second_token, first_token + 1);

    CHECK_INT(fake.count, 2);
    CHECK_INT(fake.services[0].token, first_token);
    CHECK_STR(fake.services[0].name, "Living room");
    CHECK_STR(fake.services[0].regtype, "_airplay._tcp");
    CHECK_INT(fake.services[0].port, 7000);
    CHECK_INT(fake.services[0].txt_len, 8);
    CHECK(memcmp(fake.services[0].txt, "\x07" "pw=true", 8) == 0);
    CHECK_STR(fake.services[1].regtype, "_raop._tcp");
    CHECK_INT(fake.services[1].port, 51234);
    CHECK_INT(fake.services[1].txt_len, 0);

    /* A service is withdrawn through the port it was registered with, even after a rebind. */
    fake_mdns other;
    fake_mdns_init(&other);
    CHECK_INT(ac_dns_sd_bind(&other.port), AC_OK);
    DNSServiceRefDeallocate(first);
    DNSServiceRefDeallocate(second);
    DNSServiceRefDeallocate(NULL);
    CHECK_INT(fake.unregistered_count, 2);
    CHECK_INT(fake.unregistered[0], first_token);
    CHECK_INT(fake.unregistered[1], second_token);
    CHECK_INT(other.unregistered_count, 0);

    CHECK_INT(ac_dns_sd_bind(NULL), AC_OK);
    TXTRecordDeallocate(&txt);
    fake_mdns_destroy(&other);
    fake_mdns_destroy(&fake);
}

static void test_register_platform_failure(void) {
    fake_mdns fake;
    fake_mdns_init(&fake);
    CHECK_INT(ac_dns_sd_bind(&fake.port), AC_OK);
    uint32_t before = ac_dns_sd_last_token();
    DNSServiceRef ref = (DNSServiceRef)(uintptr_t)1;
    fake.fail_with = AC_ERR_NETWORK;
    CHECK_INT(DNSServiceRegister(&ref, 0, 0, "n", "_airplay._tcp", NULL, NULL, to_network(1), 0, NULL, NULL,
                                 NULL),
              kDNSServiceErr_Unknown);
    CHECK(ref == NULL);
    fake.fail_with = AC_ERR_NOMEM;
    CHECK_INT(DNSServiceRegister(&ref, 0, 0, "n", "_airplay._tcp", NULL, NULL, to_network(1), 0, NULL, NULL,
                                 NULL),
              kDNSServiceErr_NoMemory);
    fake.fail_with = AC_ERR_INVALID;
    CHECK_INT(DNSServiceRegister(&ref, 0, 0, "n", "_airplay._tcp", NULL, NULL, to_network(1), 0, NULL, NULL,
                                 NULL),
              kDNSServiceErr_BadParam);
    CHECK_INT(ac_dns_sd_last_token(), before);
    CHECK_INT(fake.unregistered_count, 0);
    CHECK_INT(ac_dns_sd_bind(NULL), AC_OK);
    fake_mdns_destroy(&fake);
}

static void test_register_bad_arguments(void) {
    fake_mdns fake;
    fake_mdns_init(&fake);
    CHECK_INT(ac_dns_sd_bind(&fake.port), AC_OK);
    DNSServiceRef ref = NULL;
    CHECK_INT(DNSServiceRegister(NULL, 0, 0, "n", "_t._tcp", NULL, NULL, 0, 0, NULL, NULL, NULL),
              kDNSServiceErr_BadParam);
    CHECK_INT(DNSServiceRegister(&ref, 0, 0, NULL, "_t._tcp", NULL, NULL, 0, 0, NULL, NULL, NULL),
              kDNSServiceErr_BadParam);
    CHECK_INT(DNSServiceRegister(&ref, 0, 0, "n", NULL, NULL, NULL, 0, 0, NULL, NULL, NULL),
              kDNSServiceErr_BadParam);
    CHECK_INT(DNSServiceRegister(&ref, 0, 0, "n", "_t._tcp", NULL, NULL, 0, 3, NULL, NULL, NULL),
              kDNSServiceErr_BadParam);
    CHECK_INT(DNSServiceRegister(&ref, 1, 0, "n", "_t._tcp", NULL, NULL, 0, 0, NULL, NULL, NULL),
              kDNSServiceErr_Unsupported);
    CHECK_INT(DNSServiceRegister(&ref, 0, 2, "n", "_t._tcp", NULL, NULL, 0, 0, NULL, NULL, NULL),
              kDNSServiceErr_Unsupported);
    CHECK_INT(DNSServiceRegister(&ref, 0, 0, "n", "_t._tcp", "example.org", NULL, 0, 0, NULL, NULL, NULL),
              kDNSServiceErr_Unsupported);
    CHECK_INT(DNSServiceRegister(&ref, 0, 0, "n", "_t._tcp", NULL, "host.local", 0, 0, NULL, NULL, NULL),
              kDNSServiceErr_Unsupported);
    CHECK_INT(fake.count, 0);
    CHECK_INT(ac_dns_sd_bind(NULL), AC_OK);
    fake_mdns_destroy(&fake);
}

int main(void) {
    test_txt_empty();
    test_txt_entries_in_order();
    test_txt_replace_moves_to_end();
    test_txt_key_only_and_empty_value();
    test_txt_invalid_keys();
    test_txt_entry_limit();
    test_txt_grows();
    test_txt_record_size_limit();
    test_txt_caller_buffer();
    test_register_unbound();
    test_bind_rejects_incomplete_port();
    test_register_forwards_to_port();
    test_register_platform_failure();
    test_register_bad_arguments();
    CHECK_DONE();
}
