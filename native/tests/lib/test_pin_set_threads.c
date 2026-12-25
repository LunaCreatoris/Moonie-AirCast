/*
 * Moonie AirCast: the PIN lib/ holds is set from other threads while its HTTP thread uses it (native/patches 0011).
 *
 * The engine gives lib/ its code, takes it away on cancel or expiry and puts it back through
 * raop_set_plist("pin", ...) from its own threads (the API caller, the ticker), while lib/'s HTTP thread reads it
 * at /pair-pin-start and takes it at pair-setup-pin step 1. Here one thread keeps setting and clearing the PIN
 * while pair-pin-start and pair-setup-pin step 1 run against it. Checked: every answer is one the PIN rules allow
 * (200 or 403 for step 1, then 470 for the wrong proof sent), the receiver goes on, and once the setter stops a
 * PIN given by the engine still allows one entry. Built with ThreadSanitizer (just test-native-tsan), it also
 * checks those accesses are synchronised: lib/ used to read and write the PIN without any.
 */
#include <openssl/evp.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <unistd.h>

#include "check.h"
#include "pair_client.h"
#include "uxplay_harness.h"

static atomic_bool setter_stop;

static void *setter(void *arg) {
    raop_t *raop = arg;
    for (int i = 0; !atomic_load(&setter_stop); i++) {
        raop_set_plist(raop, "pin", (i % 2) ? 0 : 10000 + (i % 10000));
    }
    return NULL;
}

int main(void) {
    unlink("pin-set-threads-key.pem");
    uxplay_harness harness;
    if (uxplay_harness_start(&harness, 1, "pin-set-threads-key.pem") != 0) {
        uxplay_harness_stop(&harness);
        return 1;
    }
    unsigned char receiver_pk[32];
    CHECK(pair_client_server_key(harness.port, receiver_pk));
    EVP_PKEY *key = pair_client_new_key();

    pthread_t thread;
    CHECK_INT(pthread_create(&thread, NULL, setter, harness.raop), 0);
    for (int i = 0; i < 40; i++) {
        CHECK_INT(pair_client_post_empty(harness.port, "/pair-pin-start"), 200);
        int fd = uxplay_harness_connect(harness.port);
        CHECK(fd >= 0);
        if (fd < 0) {
            continue;
        }
        /* "0000" is usually a wrong code, not always: the setter sets 10000 + (i % 10000), which is 0000 at every
         * multiple of 10000 (i = 0 first), and a code lib/ drew may be 0000 too, so a proof may also pass */
        pair_client_setup r = pair_client_setup_pin(fd, "AA:BB:CC:DD:EE:01", "0000", key, receiver_pk);
        close(fd);
        CHECK(r.salt_status == 200 || r.salt_status == 403);
        if (r.salt_status == 200) {
            CHECK(r.proof_status == 470 || r.proof_status == 200); /* 200: the code in force was 0000 */
        }
    }
    atomic_store(&setter_stop, true);
    CHECK_INT(pthread_join(thread, NULL), 0);

    /* the setter stopped: a PIN given by the engine allows one entry, then a new pair-pin-start is needed */
    raop_set_plist(harness.raop, "pin", 10000 + 1234);
    int fd = uxplay_harness_connect(harness.port);
    CHECK(fd >= 0);
    pair_client_setup r = pair_client_setup_pin(fd, "AA:BB:CC:DD:EE:01", "0000", key, receiver_pk);
    close(fd);
    CHECK_INT(r.salt_status, 200);
    CHECK_INT(r.proof_status, 470);
    fd = uxplay_harness_connect(harness.port);
    CHECK(fd >= 0);
    r = pair_client_setup_pin(fd, "AA:BB:CC:DD:EE:01", "0000", key, receiver_pk);
    close(fd);
    CHECK_INT(r.salt_status, 403);

    EVP_PKEY_free(key);
    uxplay_harness_stop(&harness);
    unlink("pin-set-threads-key.pem");
    CHECK_DONE();
}
