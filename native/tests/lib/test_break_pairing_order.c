/*
 * Moonie AirCast breaker: pair-setup-pin steps sent out of order to the real UxPlay lib/ (with native/patches).
 *
 * lib/ keeps the SRP state of a pairing in conn->session->srp: step 1 ({method, user}) creates it, a refused
 * step 2 frees it, step 3 frees it. Steps 2 ({pk, proof}) and 3 ({epk, authTag}) use it without checking that it
 * exists (lib/pairing.c srp_validate_proof and srp_confirm_pair_setup dereference session->srp). Any client on
 * the network may send them first, before any PIN: the receiver must answer 470 and keep serving, never crash.
 *
 * Each case runs the server in a child process, so a crash fails that case only and names it.
 */
#include <openssl/evp.h>
#include <plist/plist.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "check.h"
#include "uxplay_harness.h"

/* Sends a binary plist to /pair-setup-pin on fd; returns the status (-1 when the connection broke). */
static int post_plist(int fd, plist_t request) {
    char *body = NULL;
    uint32_t body_len = 0;
    plist_to_bin(request, &body, &body_len);
    char head[256];
    snprintf(head, sizeof(head),
             "POST /pair-setup-pin RTSP/1.0\r\nCSeq: 1\r\nContent-Type: application/x-apple-binary-plist\r\n"
             "Content-Length: %u\r\n\r\n",
             body_len);
    int status = -1;
    char *out = NULL;
    size_t out_len = 0;
    char content_type[128];
    if (uxplay_harness_exchange(fd, head, body, body_len, &status, &out, &out_len, content_type,
                                sizeof(content_type)) != 0) {
        status = -1;
    }
    free(body);
    free(out);
    return status;
}

static int post_empty(unsigned short port, const char *url) {
    char head[128];
    snprintf(head, sizeof(head), "POST %s RTSP/1.0\r\nCSeq: 1\r\nContent-Length: 0\r\n\r\n", url);
    int status = -1;
    char *body = NULL;
    size_t body_len = 0;
    char content_type[128];
    if (uxplay_harness_request(port, head, NULL, 0, &status, &body, &body_len, content_type,
                               sizeof(content_type)) != 0) {
        status = -1;
    }
    free(body);
    return status;
}

static int get_info(unsigned short port) {
    int status = -1;
    char *body = NULL;
    size_t body_len = 0;
    char content_type[128];
    if (uxplay_harness_request(port, "GET /info RTSP/1.0\r\nCSeq: 1\r\n\r\n", NULL, 0, &status, &body, &body_len,
                               content_type, sizeof(content_type)) != 0) {
        status = -1;
    }
    free(body);
    return status;
}

static plist_t step1(void) {
    plist_t p = plist_new_dict();
    plist_dict_set_item(p, "method", plist_new_string("pin"));
    plist_dict_set_item(p, "user", plist_new_string("AA:BB:CC:DD:EE:01"));
    return p;
}

/* A step 2 with a well-formed shape and a wrong proof: A of 256 bytes, M of 20 bytes. */
static plist_t step2(void) {
    unsigned char a[256];
    unsigned char m[20];
    for (size_t i = 0; i < sizeof(a); i++) {
        a[i] = (unsigned char)(i * 7 + 3);
    }
    memset(m, 0x5A, sizeof(m));
    plist_t p = plist_new_dict();
    plist_dict_set_item(p, "pk", plist_new_data((const char *)a, sizeof(a)));
    plist_dict_set_item(p, "proof", plist_new_data((const char *)m, sizeof(m)));
    return p;
}

/* A step 3 with the sizes lib/ accepts (32-byte epk, 16-byte tag). */
static plist_t step3(void) {
    unsigned char epk[32];
    unsigned char tag[16];
    memset(epk, 0x11, sizeof(epk));
    memset(tag, 0x22, sizeof(tag));
    plist_t p = plist_new_dict();
    plist_dict_set_item(p, "epk", plist_new_data((const char *)epk, sizeof(epk)));
    plist_dict_set_item(p, "authTag", plist_new_data((const char *)tag, sizeof(tag)));
    return p;
}

/*
 * A step 3 sealed under the keys a session key of zeros gives. lib/ keeps the session key in the SRP state that
 * step 1 allocates zeroed, and fills it only in a verified step 2: a step 3 sent right after step 1 must not be
 * checked against that key of zeros, else anyone pairs their own key without the PIN.
 */
static void sha512_label(const char *label, unsigned char out[16]) {
    unsigned char zeros[40] = {0}; /* SRP_SESSION_KEY_SIZE */
    unsigned char h[64];
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_sha512(), NULL);
    EVP_DigestUpdate(ctx, label, strlen(label));
    EVP_DigestUpdate(ctx, zeros, sizeof(zeros));
    EVP_DigestFinal_ex(ctx, h, NULL);
    EVP_MD_CTX_free(ctx);
    memcpy(out, h, 16);
}

static plist_t step3_forged(void) {
    unsigned char key[16], iv[16], pk[32], epk[32], tag[16];
    sha512_label("Pair-Setup-AES-Key", key);
    sha512_label("Pair-Setup-AES-IV", iv);
    iv[15]++;
    memset(pk, 0x77, sizeof(pk)); /* the key the attacker wants paired */
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    int n = 0;
    EVP_EncryptInit_ex(ctx, EVP_aes_128_gcm(), NULL, NULL, NULL);
    EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 16, NULL);
    EVP_EncryptInit_ex(ctx, NULL, NULL, key, iv);
    EVP_EncryptUpdate(ctx, epk, &n, pk, sizeof(pk));
    EVP_EncryptFinal_ex(ctx, epk + n, &n);
    EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, tag);
    EVP_CIPHER_CTX_free(ctx);
    plist_t p = plist_new_dict();
    plist_dict_set_item(p, "epk", plist_new_data((const char *)epk, sizeof(epk)));
    plist_dict_set_item(p, "authTag", plist_new_data((const char *)tag, sizeof(tag)));
    return p;
}

static int send_step(int fd, plist_t (*make)(void)) {
    plist_t p = make();
    int status = post_plist(fd, p);
    plist_free(p);
    return status;
}

/* ---- Cases (each in its own child process) --------------------------------------------------------------- */

/* Expected: step 2 with no step 1 before it is refused (470) and the receiver keeps answering. */
static int case_step2_first(uxplay_harness *h) {
    int fd = uxplay_harness_connect(h->port);
    CHECK(fd >= 0);
    CHECK_INT(send_step(fd, step2), 470);
    close(fd);
    CHECK_INT(get_info(h->port), 200);
    return check_failures;
}

/* Expected: step 3 with no step 1 or 2 before it is refused (470) and the receiver keeps answering. */
static int case_step3_first(uxplay_harness *h) {
    int fd = uxplay_harness_connect(h->port);
    CHECK(fd >= 0);
    CHECK_INT(send_step(fd, step3), 470);
    close(fd);
    CHECK_INT(get_info(h->port), 200);
    return check_failures;
}

/* Expected: a client that retries step 2 after a wrong proof (lib/ freed the SRP state) gets 470 again. */
static int case_step2_retried_after_refusal(uxplay_harness *h) {
    CHECK_INT(post_empty(h->port, "/pair-pin-start"), 200);
    CHECK(uxplay_harness_wait_pins(h, 1, 10000));
    int fd = uxplay_harness_connect(h->port);
    CHECK(fd >= 0);
    CHECK_INT(send_step(fd, step1), 200);
    CHECK_INT(send_step(fd, step2), 470);
    CHECK_INT(send_step(fd, step2), 470);
    close(fd);
    CHECK_INT(get_info(h->port), 200);
    return check_failures;
}

/* Expected: step 3 after a refused step 2 (no SRP state left) is refused (470), no crash. */
static int case_step3_after_refused_step2(uxplay_harness *h) {
    CHECK_INT(post_empty(h->port, "/pair-pin-start"), 200);
    CHECK(uxplay_harness_wait_pins(h, 1, 10000));
    int fd = uxplay_harness_connect(h->port);
    CHECK(fd >= 0);
    CHECK_INT(send_step(fd, step1), 200);
    CHECK_INT(send_step(fd, step2), 470);
    CHECK_INT(send_step(fd, step3), 470);
    close(fd);
    CHECK_INT(get_info(h->port), 200);
    return check_failures;
}

/* Expected: step 3 right after step 1 (no verified proof) is refused (470), even sealed under a key of zeros. */
static int case_step3_forged_after_step1(uxplay_harness *h) {
    CHECK_INT(post_empty(h->port, "/pair-pin-start"), 200);
    CHECK(uxplay_harness_wait_pins(h, 1, 10000));
    int fd = uxplay_harness_connect(h->port);
    CHECK(fd >= 0);
    CHECK_INT(send_step(fd, step1), 200);
    CHECK_INT(send_step(fd, step3_forged), 470);
    CHECK_INT(send_step(fd, step2), 470); /* the state of step 1 is used up */
    close(fd);
    CHECK_INT(get_info(h->port), 200);
    return check_failures;
}

typedef struct break_case {
    const char *name;
    int (*fn)(uxplay_harness *h);
} break_case;

static const break_case cases[] = {
    {"step2_first", case_step2_first},
    {"step3_first", case_step3_first},
    {"step2_retried_after_refusal", case_step2_retried_after_refusal},
    {"step3_after_refused_step2", case_step3_after_refused_step2},
    {"step3_forged_after_step1", case_step3_forged_after_step1},
    {NULL, NULL},
};

static int run_child(const break_case *c) {
    char keyfile[128];
    snprintf(keyfile, sizeof(keyfile), "break-%s-key.pem", c->name);
    unlink(keyfile);
    uxplay_harness h;
    if (uxplay_harness_start(&h, 1, keyfile) != 0) {
        uxplay_harness_stop(&h);
        return 2;
    }
    int failures = c->fn(&h);
    uxplay_harness_stop(&h);
    unlink(keyfile);
    return failures ? 1 : 0;
}

int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    int failed = 0;
    int ran = 0;
    for (const break_case *c = cases; c->name; c++) {
        if (argc > 1 && strcmp(argv[1], c->name) != 0) {
            continue;
        }
        ran++;
        fflush(stderr);
        pid_t pid = fork();
        if (pid == 0) {
            _exit(run_child(c));
        }
        int status = 0;
        waitpid(pid, &status, 0);
        if (WIFSIGNALED(status)) {
            fprintf(stderr, "== %s: the receiver crashed (signal %d)\n", c->name, WTERMSIG(status));
            failed++;
        } else if (WEXITSTATUS(status) != 0) {
            fprintf(stderr, "== %s: failed (exit %d)\n", c->name, WEXITSTATUS(status));
            failed++;
        } else {
            fprintf(stderr, "== %s: passed\n", c->name);
        }
    }
    if (ran == 0) {
        fprintf(stderr, "no case named %s\n", argv[1]);
        return 1;
    }
    return failed ? 1 : 0;
}
