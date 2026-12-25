/* Moonie AirCast tests: the client side of AirPlay pairing. See pair_client.h. */
#include "pair_client.h"

#include <openssl/bn.h>
#include <plist/plist.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "uxplay_harness.h"

#define SHA1_LEN 20
#define SESSION_KEY_LEN (2 * SHA1_LEN)

/* RFC 5054, appendix A, 2048-bit group: the one lib/pairing.h selects (SRP_NG_2048), generator 2. */
static const char group_n_hex[] =
    "AC6BDB41324A9A9BF166DE5E1389582FAF72B6651987EE07FC3192943DB56050A37329CBB4"
    "A099ED8193E0757767A13DD52312AB4B03310DCD7F48A9DA04FD50E8083969EDB767B0CF60"
    "95179A163AB3661A05FBD5FAAAE82918A9962F0B93B855F97993EC975EEAA80D740ADBF4FF"
    "747359D041D5C33EA71D281E446B14773BCA97B43A23FB801676BD207A436C6481F1D2B907"
    "8717461A5B9D32E688F87748544523B524B0D57D5EA77A2775D2ECFA032CFBDBF52FB37861"
    "60279004E57AE6AF874E7303CE53299CCC041C7BC308D82A5698F3A8D0C38271AE35F8E9DB"
    "FBB694B5C803D89F7AE435DE236D525F54759B65E372FCD68EF20FA7111F9E4AFF73";

/* ---- Hash and number helpers ------------------------------------------------------------------------------ */

static void digest(const EVP_MD *md, const unsigned char *const parts[], const size_t lens[], int count,
                   unsigned char *out) {
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, md, NULL);
    for (int i = 0; i < count; i++) {
        EVP_DigestUpdate(ctx, parts[i], lens[i]);
    }
    EVP_DigestFinal_ex(ctx, out, NULL);
    EVP_MD_CTX_free(ctx);
}

/* Big-endian bytes of n: minimal length (pad 0), or left-padded to pad bytes. Caller frees. */
static unsigned char *bn_bytes(const BIGNUM *n, int pad, size_t *len) {
    int size = pad > 0 ? pad : BN_num_bytes(n);
    unsigned char *out = calloc((size_t)size + 1, 1);
    if (pad > 0) {
        BN_bn2binpad(n, out, pad);
    } else {
        BN_bn2bin(n, out);
    }
    *len = (size_t)size;
    return out;
}

static void sha1_bn(const BIGNUM *n, unsigned char out[SHA1_LEN]) {
    size_t len = 0;
    unsigned char *bytes = bn_bytes(n, 0, &len);
    const unsigned char *parts[] = {bytes};
    const size_t lens[] = {len};
    digest(EVP_sha1(), parts, lens, 1, out);
    free(bytes);
}

/* H(PAD(a) | PAD(b)) as a number (RFC 5054 k and u). */
static BIGNUM *sha1_padded_pair(const BIGNUM *a, const BIGNUM *b, int pad) {
    size_t la = 0, lb = 0;
    unsigned char *ba = bn_bytes(a, pad, &la);
    unsigned char *bb = bn_bytes(b, pad, &lb);
    const unsigned char *parts[] = {ba, bb};
    const size_t lens[] = {la, lb};
    unsigned char h[SHA1_LEN];
    digest(EVP_sha1(), parts, lens, 2, h);
    free(ba);
    free(bb);
    return BN_bin2bn(h, SHA1_LEN, NULL);
}

/* The first 16 bytes of SHA-512(label | key). */
static void derive16(const char *label, const unsigned char *key, size_t key_len, unsigned char out[16]) {
    const unsigned char *parts[] = {(const unsigned char *)label, key};
    const size_t lens[] = {strlen(label), key_len};
    unsigned char h[64];
    digest(EVP_sha512(), parts, lens, 2, h);
    memcpy(out, h, 16);
}

/* ---- Requests --------------------------------------------------------------------------------------------- */

static unsigned char *plist_data(plist_t dict, const char *key, size_t *len) {
    plist_t item = dict ? plist_dict_get_item(dict, key) : NULL;
    *len = 0;
    if (item == NULL || plist_get_node_type(item) != PLIST_DATA) {
        return NULL;
    }
    char *data = NULL;
    uint64_t size = 0;
    plist_get_data_val(item, &data, &size);
    *len = (size_t)size;
    return (unsigned char *)data;
}

/* Sends body to method_url on fd; returns the status, and the response body (caller frees) when out is given. */
static int send_request(int fd, const char *method_url, const char *type, const void *body, size_t len, char **out,
                        size_t *out_len) {
    char head[256];
    snprintf(head, sizeof(head), "%s RTSP/1.0\r\nCSeq: 1\r\nContent-Type: %s\r\nContent-Length: %zu\r\n\r\n",
             method_url, type, len);
    int status = -1;
    char *reply = NULL;
    size_t reply_len = 0;
    char content_type[128];
    if (uxplay_harness_exchange(fd, head, body, len, &status, &reply, &reply_len, content_type,
                                sizeof(content_type)) != 0) {
        status = -1;
    }
    if (out != NULL) {
        *out = reply;
        *out_len = reply_len;
    } else {
        free(reply);
    }
    return status;
}

/* Sends a binary plist to method_url on fd; returns the status and the parsed response (or NULL). */
static int post_plist(int fd, const char *method_url, plist_t request, plist_t *response) {
    char *body = NULL;
    uint32_t body_len = 0;
    plist_to_bin(request, &body, &body_len);
    char *out = NULL;
    size_t out_len = 0;
    int status = send_request(fd, method_url, "application/x-apple-binary-plist", body, body_len, &out, &out_len);
    free(body);
    if (response != NULL) {
        *response = NULL;
        if (out != NULL && out_len > 0) {
            plist_from_bin(out, (uint32_t)out_len, response);
        }
    }
    free(out);
    return status;
}

int pair_client_post_empty(unsigned short port, const char *url) {
    char head[128];
    snprintf(head, sizeof(head), "POST %s RTSP/1.0\r\nCSeq: 1\r\nContent-Length: 0\r\n\r\n", url);
    int status = 0;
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

bool pair_client_server_key(unsigned short port, unsigned char out[32]) {
    int status = 0;
    char *body = NULL;
    size_t body_len = 0;
    char content_type[128];
    bool found = false;
    if (uxplay_harness_request(port, "GET /info RTSP/1.0\r\nCSeq: 1\r\n\r\n", NULL, 0, &status, &body, &body_len,
                               content_type, sizeof(content_type)) == 0 &&
        status == 200) {
        plist_t root = NULL;
        plist_from_bin(body, (uint32_t)body_len, &root);
        size_t len = 0;
        unsigned char *pk = plist_data(root, "pk", &len);
        if (pk != NULL && len == 32) {
            memcpy(out, pk, 32);
            found = true;
        }
        plist_mem_free(pk);
        plist_free(root);
    }
    free(body);
    return found;
}

EVP_PKEY *pair_client_new_key(void) {
    return EVP_PKEY_Q_keygen(NULL, NULL, "ED25519");
}

/* ---- AES-128-GCM with a 16-byte IV and no associated data, as lib/crypto.c ------------------------------- */

static bool gcm(bool encrypt, const unsigned char *in, int len, unsigned char *out, const unsigned char key[16],
                const unsigned char iv[16], unsigned char tag[16]) {
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    int n = 0;
    bool ok = EVP_CipherInit_ex(ctx, EVP_aes_128_gcm(), NULL, NULL, NULL, encrypt ? 1 : 0) == 1 &&
              EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 16, NULL) == 1 &&
              EVP_CipherInit_ex(ctx, NULL, NULL, key, iv, encrypt ? 1 : 0) == 1 &&
              EVP_CipherUpdate(ctx, out, &n, in, len) == 1;
    if (ok && !encrypt) {
        ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, tag) == 1;
    }
    ok = ok && EVP_CipherFinal_ex(ctx, out + n, &n) == 1;
    if (ok && encrypt) {
        ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, tag) == 1;
    }
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

/* ---- pair-setup-pin --------------------------------------------------------------------------------------- */

pair_client_setup pair_client_setup_pin(int fd, const char *user, const char *pin, EVP_PKEY *client_key,
                                        const unsigned char receiver_pk[32]) {
    pair_client_setup result;
    memset(&result, 0, sizeof(result));
    BN_CTX *bn = BN_CTX_new();
    BIGNUM *N = NULL;
    BN_hex2bn(&N, group_n_hex);
    BIGNUM *g = BN_new();
    BN_set_word(g, 2);
    int n_len = BN_num_bytes(N);
    BIGNUM *a = BN_new(), *A = BN_new(), *B = NULL, *s = NULL, *x = NULL, *k = NULL, *u = NULL, *v = BN_new(),
           *base = BN_new(), *exponent = BN_new(), *S = BN_new(), *t = BN_new();
    unsigned char *salt = NULL, *b_bytes = NULL, *a_bytes = NULL;
    size_t b_len = 0, a_len = 0;

    /* Step 1: method and user; the receiver answers with salt and B. */
    plist_t request = plist_new_dict();
    plist_dict_set_item(request, "method", plist_new_string("pin"));
    plist_dict_set_item(request, "user", plist_new_string(user));
    plist_t response = NULL;
    result.salt_status = post_plist(fd, "POST /pair-setup-pin", request, &response);
    plist_free(request);
    salt = plist_data(response, "salt", &result.salt_len);
    b_bytes = plist_data(response, "pk", &b_len);
    plist_free(response);
    if (result.salt_status != 200 || salt == NULL || b_bytes == NULL) {
        goto done;
    }

    /* Client values: x = H(s | H(I ":" P)), A = g^a, k = H(N | PAD(g)), u = H(PAD(A) | PAD(B)). */
    s = BN_bin2bn(salt, (int)result.salt_len, NULL);
    B = BN_bin2bn(b_bytes, (int)b_len, NULL);
    {
        unsigned char inner[SHA1_LEN];
        const unsigned char *parts[] = {(const unsigned char *)user, (const unsigned char *)":",
                                        (const unsigned char *)pin};
        const size_t lens[] = {strlen(user), 1, strlen(pin)};
        digest(EVP_sha1(), parts, lens, 3, inner);
        size_t s_len = 0;
        unsigned char *s_bytes = bn_bytes(s, 0, &s_len);
        const unsigned char *xparts[] = {s_bytes, inner};
        const size_t xlens[] = {s_len, SHA1_LEN};
        unsigned char xh[SHA1_LEN];
        digest(EVP_sha1(), xparts, xlens, 2, xh);
        free(s_bytes);
        x = BN_bin2bn(xh, SHA1_LEN, NULL);
    }
    BN_rand(a, 256, -1, 0);
    BN_mod_exp(A, g, a, N, bn);
    k = sha1_padded_pair(N, g, n_len);
    u = sha1_padded_pair(A, B, n_len);

    /* S = (B - k g^x) ^ (a + u x) mod N */
    BN_mod_exp(v, g, x, N, bn);
    BN_mod_mul(t, k, v, N, bn);
    BN_mod_sub(base, B, t, N, bn);
    BN_mul(t, u, x, bn);
    BN_add(exponent, a, t);
    BN_mod_exp(S, base, exponent, N, bn);

    unsigned char K[SESSION_KEY_LEN];
    {
        size_t s_len = 0;
        unsigned char *s_bytes = bn_bytes(S, 0, &s_len);
        static const unsigned char counter0[4] = {0, 0, 0, 0};
        static const unsigned char counter1[4] = {0, 0, 0, 1};
        const unsigned char *p0[] = {s_bytes, counter0};
        const unsigned char *p1[] = {s_bytes, counter1};
        const size_t lens[] = {s_len, 4};
        digest(EVP_sha1(), p0, lens, 2, K);
        digest(EVP_sha1(), p1, lens, 2, K + SHA1_LEN);
        free(s_bytes);
    }

    /* M = H(H(N) xor H(g) | H(I) | s | A | B | K) */
    unsigned char M[SHA1_LEN];
    {
        unsigned char hn[SHA1_LEN], hg[SHA1_LEN], hi[SHA1_LEN], hx[SHA1_LEN];
        sha1_bn(N, hn);
        sha1_bn(g, hg);
        for (int i = 0; i < SHA1_LEN; i++) {
            hx[i] = hn[i] ^ hg[i];
        }
        const unsigned char *ip[] = {(const unsigned char *)user};
        const size_t il[] = {strlen(user)};
        digest(EVP_sha1(), ip, il, 1, hi);
        size_t s_len = 0, A_len = 0, B_len = 0;
        unsigned char *sb = bn_bytes(s, 0, &s_len), *Ab = bn_bytes(A, 0, &A_len), *Bb = bn_bytes(B, 0, &B_len);
        const unsigned char *parts[] = {hx, hi, sb, Ab, Bb, K};
        const size_t lens[] = {SHA1_LEN, SHA1_LEN, s_len, A_len, B_len, SESSION_KEY_LEN};
        digest(EVP_sha1(), parts, lens, 6, M);
        free(sb);
        free(Ab);
        free(Bb);
    }

    /* Step 2: A and M; the receiver answers with H(A | M | K). */
    a_bytes = bn_bytes(A, 0, &a_len);
    request = plist_new_dict();
    plist_dict_set_item(request, "pk", plist_new_data((const char *)a_bytes, a_len));
    plist_dict_set_item(request, "proof", plist_new_data((const char *)M, SHA1_LEN));
    result.proof_status = post_plist(fd, "POST /pair-setup-pin", request, &response);
    plist_free(request);
    {
        size_t proof_len = 0;
        unsigned char *proof = plist_data(response, "proof", &proof_len);
        plist_free(response);
        unsigned char expected[SHA1_LEN];
        const unsigned char *parts[] = {a_bytes, M, K};
        const size_t lens[] = {a_len, SHA1_LEN, SESSION_KEY_LEN};
        digest(EVP_sha1(), parts, lens, 3, expected);
        result.server_proof_ok = proof != NULL && proof_len == SHA1_LEN && memcmp(proof, expected, SHA1_LEN) == 0;
        plist_mem_free(proof);
    }
    if (result.proof_status != 200 || !result.server_proof_ok) {
        goto done;
    }

    /* Step 3: the client's Ed25519 key sealed under keys derived from K; the receiver's comes back sealed. */
    {
        unsigned char aes_key[16], aes_iv[16];
        derive16("Pair-Setup-AES-Key", K, SESSION_KEY_LEN, aes_key);
        derive16("Pair-Setup-AES-IV", K, SESSION_KEY_LEN, aes_iv);
        aes_iv[15]++;
        unsigned char client_pk[32];
        size_t client_pk_len = sizeof(client_pk);
        EVP_PKEY_get_raw_public_key(client_key, client_pk, &client_pk_len);
        unsigned char epk[32], tag[16];
        if (!gcm(true, client_pk, 32, epk, aes_key, aes_iv, tag)) {
            goto done;
        }
        request = plist_new_dict();
        plist_dict_set_item(request, "epk", plist_new_data((const char *)epk, sizeof(epk)));
        plist_dict_set_item(request, "authTag", plist_new_data((const char *)tag, sizeof(tag)));
        result.key_status = post_plist(fd, "POST /pair-setup-pin", request, &response);
        plist_free(request);
        size_t server_epk_len = 0, server_tag_len = 0;
        unsigned char *server_epk = plist_data(response, "epk", &server_epk_len);
        unsigned char *server_tag = plist_data(response, "authTag", &server_tag_len);
        plist_free(response);
        unsigned char opened[32];
        aes_iv[15]++;
        result.server_key_ok = server_epk != NULL && server_epk_len == 32 && server_tag != NULL &&
                               server_tag_len == 16 &&
                               gcm(false, server_epk, 32, opened, aes_key, aes_iv, server_tag) &&
                               memcmp(opened, receiver_pk, 32) == 0;
        plist_mem_free(server_epk);
        plist_mem_free(server_tag);
    }

done:
    plist_mem_free(salt);
    plist_mem_free(b_bytes);
    free(a_bytes);
    BN_free(N);
    BN_free(g);
    BN_free(a);
    BN_free(A);
    BN_free(B);
    BN_free(s);
    BN_free(x);
    BN_free(k);
    BN_free(u);
    BN_free(v);
    BN_free(base);
    BN_free(exponent);
    BN_free(S);
    BN_free(t);
    BN_CTX_free(bn);
    return result;
}

int pair_client_setup_transient(int fd, EVP_PKEY *client_key) {
    unsigned char pk[32];
    size_t len = sizeof(pk);
    EVP_PKEY_get_raw_public_key(client_key, pk, &len);
    return send_request(fd, "POST /pair-setup", "application/octet-stream", pk, sizeof(pk), NULL, NULL);
}

/* ---- pair-verify ------------------------------------------------------------------------------------------ */

pair_client_verify pair_client_verify_key(int fd, EVP_PKEY *client_key) {
    pair_client_verify result;
    memset(&result, 0, sizeof(result));
    EVP_PKEY *ours = EVP_PKEY_Q_keygen(NULL, NULL, "X25519");
    EVP_PKEY *theirs = NULL;
    unsigned char our_x[32], ed_pk[32];
    size_t len = sizeof(our_x);
    EVP_PKEY_get_raw_public_key(ours, our_x, &len);
    len = sizeof(ed_pk);
    EVP_PKEY_get_raw_public_key(client_key, ed_pk, &len);

    /* Step 1: 1 0 0 0, our X25519 key, our Ed25519 key; the receiver answers its X25519 key and its signature. */
    unsigned char step1[4 + 32 + 32] = {1, 0, 0, 0};
    memcpy(step1 + 4, our_x, 32);
    memcpy(step1 + 36, ed_pk, 32);
    char *reply = NULL;
    result.step1_status =
        send_request(fd, "POST /pair-verify", "application/octet-stream", step1, sizeof(step1), &reply,
                     &result.step1_len);
    if (result.step1_status != 200 || result.step1_len != 96) {
        free(reply);
        EVP_PKEY_free(ours);
        return result;
    }
    unsigned char their_x[32];
    memcpy(their_x, reply, 32);
    free(reply);

    /* The shared secret, and the AES-128-CTR key and IV lib/ derives from it. */
    theirs = EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, NULL, their_x, 32);
    unsigned char secret[32];
    size_t secret_len = sizeof(secret);
    EVP_PKEY_CTX *derive = EVP_PKEY_CTX_new(ours, NULL);
    bool ok = theirs != NULL && EVP_PKEY_derive_init(derive) == 1 && EVP_PKEY_derive_set_peer(derive, theirs) == 1 &&
              EVP_PKEY_derive(derive, secret, &secret_len) == 1;
    EVP_PKEY_CTX_free(derive);
    unsigned char key[16], iv[16];
    derive16("Pair-Verify-AES-Key", secret, sizeof(secret), key);
    derive16("Pair-Verify-AES-IV", secret, sizeof(secret), iv);

    /* Step 2: our signature of (our X25519 key | theirs), sealed with the second 64 bytes of the key stream (the
     * receiver used the first 64 for its own signature). */
    unsigned char msg[64], sig[64];
    memcpy(msg, our_x, 32);
    memcpy(msg + 32, their_x, 32);
    size_t sig_len = sizeof(sig);
    EVP_MD_CTX *sign = EVP_MD_CTX_new();
    ok = ok && EVP_DigestSignInit(sign, NULL, NULL, NULL, client_key) == 1 &&
         EVP_DigestSign(sign, sig, &sig_len, msg, sizeof(msg)) == 1;
    EVP_MD_CTX_free(sign);
    unsigned char step2[4 + 64] = {0, 0, 0, 0};
    EVP_CIPHER_CTX *ctr = EVP_CIPHER_CTX_new();
    unsigned char skip[64] = {0};
    int n = 0;
    ok = ok && EVP_EncryptInit_ex(ctr, EVP_aes_128_ctr(), NULL, key, iv) == 1 &&
         EVP_EncryptUpdate(ctr, skip, &n, skip, sizeof(skip)) == 1 &&
         EVP_EncryptUpdate(ctr, step2 + 4, &n, sig, sizeof(sig)) == 1;
    EVP_CIPHER_CTX_free(ctr);
    if (ok) {
        result.step2_status =
            send_request(fd, "POST /pair-verify", "application/octet-stream", step2, sizeof(step2), NULL, NULL);
    }
    EVP_PKEY_free(theirs);
    EVP_PKEY_free(ours);
    return result;
}

bool pair_client_verified(const pair_client_verify *v) {
    return v->step1_status == 200 && v->step1_len == 96 && v->step2_status == 200;
}

/* ---- SETUP ------------------------------------------------------------------------------------------------ */

int pair_client_setup_session(int fd, const char *device_id, const char *name) {
    return pair_client_setup_session_sized(fd, device_id, name, 72, 16);
}

static int setup_session(int fd, const char *device_id, const char *name, size_t ekey_len, size_t eiv_len,
                         uint16_t timing_port) {
    unsigned char ekey[128];
    unsigned char eiv[128];
    if (ekey_len > sizeof(ekey) || eiv_len > sizeof(eiv)) {
        return -1;
    }
    memset(ekey, 0x42, sizeof(ekey));
    memset(eiv, 0x24, sizeof(eiv));
    plist_t p = plist_new_dict();
    plist_dict_set_item(p, "deviceID", plist_new_string(device_id));
    plist_dict_set_item(p, "model", plist_new_string("Mac14,2"));
    plist_dict_set_item(p, "name", plist_new_string(name));
    plist_dict_set_item(p, "ekey", plist_new_data((const char *)ekey, ekey_len));
    plist_dict_set_item(p, "eiv", plist_new_data((const char *)eiv, eiv_len));
    if (timing_port != 0) {
        plist_dict_set_item(p, "timingPort", plist_new_uint(timing_port));
    }
    int status = post_plist(fd, "SETUP rtsp://127.0.0.1/1", p, NULL);
    plist_free(p);
    return status;
}

int pair_client_setup_session_sized(int fd, const char *device_id, const char *name, size_t ekey_len,
                                    size_t eiv_len) {
    return setup_session(fd, device_id, name, ekey_len, eiv_len, 0);
}

int pair_client_setup_session_timing(int fd, const char *device_id, const char *name, uint16_t timing_port) {
    return setup_session(fd, device_id, name, 72, 16, timing_port);
}
