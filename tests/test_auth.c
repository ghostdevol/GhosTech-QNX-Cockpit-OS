/*
 * test_auth.c - host tests for the owner-device rotation core.
 *
 * These tests guard the four review fixes: the payload bytes
 * are big-endian and tagged (FIX 1 + 2), a cert never verifies
 * twice - not even across a restart (FIX 3), and a rotated key
 * must prove possession before it is trusted (FIX 4). If a
 * check fails, the library is wrong - not the check.
 */
#include "rotation.h"
#include "epoch_store.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static int checks = 0;
static int failures = 0;

#define CHECK(cond) do {                                                \
        checks++;                                                       \
        if (!(cond)) {                                                  \
            failures++;                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                               \
    } while (0)

#define STORE_PATH "build/test_epoch_store.txt"
#define STORE_TMP  "build/test_epoch_store.txt.tmp"

static uint64_t now_sec(void)
{
    return (uint64_t)time(NULL);
}

/* The FIX 1 regression test: the signed payload is a byte
 * format, so assert the exact bytes at the documented offsets. */
static void test_payload_format(void)
{
    EVP_PKEY *id = NULL, *work = NULL;
    uint8_t id_pub[ROTATION_PUB_LEN];
    rotation_cert_t cert;
    uint8_t payload[ROTATION_PAYLOAD_LEN];
    static const uint8_t epoch_be[8] =
        { 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08 };
    static const uint8_t expires_be[8] =
        { 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18 };

    CHECK(ROTATION_PAYLOAD_LEN == 90);
    CHECK(rotation_identity_keygen(&id, id_pub) == ROT_OK);
    CHECK(rotation_cert_create(id, 0x0102030405060708ULL,
                               0x1112131415161718ULL,
                               &work, &cert) == ROT_OK);

    rotation_cert_serialize_payload(&cert, payload);
    CHECK(memcmp(payload + ROTATION_PAYLOAD_OFF_TAG,
                 "ROTATIONv1", ROTATION_TAG_LEN) == 0);
    CHECK(memcmp(payload + ROTATION_PAYLOAD_OFF_EPOCH, epoch_be, 8) == 0);
    CHECK(memcmp(payload + ROTATION_PAYLOAD_OFF_EXPIRES, expires_be, 8) == 0);
    CHECK(memcmp(payload + ROTATION_PAYLOAD_OFF_IDENTITY, id_pub,
                 ROTATION_PUB_LEN) == 0);
    CHECK(memcmp(payload + ROTATION_PAYLOAD_OFF_ROTATED, cert.rotated_pub,
                 ROTATION_PUB_LEN) == 0);

    EVP_PKEY_free(work);
    EVP_PKEY_free(id);
}

static void test_valid_cert_and_commit(void)
{
    EVP_PKEY *id = NULL, *work = NULL;
    uint8_t id_pub[ROTATION_PUB_LEN];
    rotation_cert_t cert;
    epoch_store_t store;

    remove(STORE_PATH);
    CHECK(epoch_store_open(&store, STORE_PATH) == ROT_OK);
    CHECK(epoch_store_last(&store) == 0);

    CHECK(rotation_identity_keygen(&id, id_pub) == ROT_OK);
    CHECK(rotation_cert_create(id, 1, now_sec() + 3600, &work, &cert) == ROT_OK);

    CHECK(rotation_cert_verify(&cert, id_pub, 0, now_sec()) == ROT_OK);
    CHECK(rotation_cert_verify_and_commit(&cert, id_pub, &store,
                                          now_sec()) == ROT_OK);
    CHECK(epoch_store_last(&store) == 1);

    EVP_PKEY_free(work);
    EVP_PKEY_free(id);
}

static void test_tamper_and_identity(void)
{
    EVP_PKEY *id_a = NULL, *id_b = NULL, *work = NULL;
    uint8_t pub_a[ROTATION_PUB_LEN], pub_b[ROTATION_PUB_LEN];
    rotation_cert_t cert, tampered;

    CHECK(rotation_identity_keygen(&id_a, pub_a) == ROT_OK);
    CHECK(rotation_identity_keygen(&id_b, pub_b) == ROT_OK);
    CHECK(rotation_cert_create(id_a, 7, now_sec() + 3600, &work, &cert) == ROT_OK);
    EVP_PKEY_free(work);
    work = NULL;

    /* One flipped byte in the rotated key: signature must fail. */
    tampered = cert;
    tampered.rotated_pub[0] ^= 0x01;
    CHECK(rotation_cert_verify(&tampered, pub_a, 0, now_sec()) ==
          ROT_ERR_BAD_SIGNATURE);

    /* One flipped byte in the signature itself. */
    tampered = cert;
    tampered.signature[63] ^= 0x80;
    CHECK(rotation_cert_verify(&tampered, pub_a, 0, now_sec()) ==
          ROT_ERR_BAD_SIGNATURE);

    /* A cert from a different identity names that identity:
     * the vehicle rejects it as not its owner's key. */
    CHECK(rotation_cert_create(id_b, 7, now_sec() + 3600, &work, &cert) == ROT_OK);
    EVP_PKEY_free(work);
    work = NULL;
    CHECK(rotation_cert_verify(&cert, pub_a, 0, now_sec()) == ROT_ERR_IDENTITY);

    /* Forgery: paste the real identity pub over the foreign
     * cert. The identity check passes; the signature, made by
     * the other key over the other payload, must not. */
    memcpy(cert.identity_pub, pub_a, ROTATION_PUB_LEN);
    CHECK(rotation_cert_verify(&cert, pub_a, 0, now_sec()) ==
          ROT_ERR_BAD_SIGNATURE);

    EVP_PKEY_free(id_b);
    EVP_PKEY_free(id_a);
}

static void test_expired(void)
{
    EVP_PKEY *id = NULL, *work = NULL;
    uint8_t id_pub[ROTATION_PUB_LEN];
    rotation_cert_t cert;

    CHECK(rotation_identity_keygen(&id, id_pub) == ROT_OK);
    CHECK(rotation_cert_create(id, 3, now_sec() - 60, &work, &cert) == ROT_OK);
    CHECK(rotation_cert_verify(&cert, id_pub, 0, now_sec()) == ROT_ERR_EXPIRED);

    EVP_PKEY_free(work);
    EVP_PKEY_free(id);
}

static void test_replay_and_restart(void)
{
    EVP_PKEY *id = NULL, *work = NULL;
    uint8_t id_pub[ROTATION_PUB_LEN];
    rotation_cert_t cert1, cert2;
    epoch_store_t store, reopened;

    remove(STORE_PATH);
    CHECK(rotation_identity_keygen(&id, id_pub) == ROT_OK);
    CHECK(rotation_cert_create(id, 10, now_sec() + 3600, &work, &cert1) == ROT_OK);
    EVP_PKEY_free(work);
    work = NULL;
    CHECK(rotation_cert_create(id, 11, now_sec() + 3600, &work, &cert2) == ROT_OK);
    EVP_PKEY_free(work);
    work = NULL;

    CHECK(epoch_store_open(&store, STORE_PATH) == ROT_OK);
    CHECK(rotation_cert_verify_and_commit(&cert1, id_pub, &store,
                                          now_sec()) == ROT_OK);
    /* The same cert a second time is a replay, full stop. */
    CHECK(rotation_cert_verify_and_commit(&cert1, id_pub, &store,
                                          now_sec()) == ROT_ERR_EPOCH_REPLAY);
    CHECK(rotation_cert_verify(&cert1, id_pub, 10, now_sec()) ==
          ROT_ERR_EPOCH_REPLAY);

    /* Simulated restart: a fresh store object reads the epoch
     * back from disk, and the old cert is STILL a replay. */
    CHECK(epoch_store_open(&reopened, STORE_PATH) == ROT_OK);
    CHECK(epoch_store_last(&reopened) == 10);
    CHECK(rotation_cert_verify_and_commit(&cert1, id_pub, &reopened,
                                          now_sec()) == ROT_ERR_EPOCH_REPLAY);
    /* ...while the next epoch still rotates in cleanly. */
    CHECK(rotation_cert_verify_and_commit(&cert2, id_pub, &reopened,
                                          now_sec()) == ROT_OK);
    CHECK(epoch_store_last(&reopened) == 11);

    EVP_PKEY_free(id);
    remove(STORE_PATH);
}

static void test_epoch_store_rules(void)
{
    epoch_store_t store;
    FILE *f;

    remove(STORE_PATH);
    CHECK(epoch_store_open(&store, STORE_PATH) == ROT_OK);
    CHECK(epoch_store_commit(&store, 5) == ROT_OK);
    CHECK(epoch_store_commit(&store, 5) == ROT_ERR_EPOCH_REPLAY);
    CHECK(epoch_store_commit(&store, 4) == ROT_ERR_EPOCH_REPLAY);
    CHECK(epoch_store_last(&store) == 5);
    remove(STORE_TMP); /* a successful commit leaves no temp behind */

    /* Corruption fails closed: no silent reset to 0. */
    f = fopen(STORE_PATH, "w");
    CHECK(f != NULL);
    if (f != NULL) {
        fputs("banana\n", f);
        fclose(f);
    }
    CHECK(epoch_store_open(&store, STORE_PATH) == ROT_ERR_IO);
    remove(STORE_PATH);
}

static void test_proof_of_possession(void)
{
    EVP_PKEY *id = NULL, *work = NULL, *attacker = NULL;
    EVP_PKEY *veh_eph = NULL;
    uint8_t id_pub[ROTATION_PUB_LEN];
    uint8_t veh_eph_pub[ROTATION_PUB_LEN];
    uint8_t attacker_pub[ROTATION_PUB_LEN];
    uint8_t challenge[ROTATION_CHALLENGE_LEN];
    uint8_t other_challenge[ROTATION_CHALLENGE_LEN];
    uint8_t proof[ROTATION_PROOF_LEN];
    rotation_cert_t cert;

    CHECK(rotation_identity_keygen(&id, id_pub) == ROT_OK);
    CHECK(rotation_cert_create(id, 1, now_sec() + 3600, &work, &cert) == ROT_OK);

    /* Vehicle side of the handshake: ephemeral key + challenge. */
    CHECK(rotation_working_keygen(&veh_eph, veh_eph_pub) == ROT_OK);
    CHECK(rotation_pop_new_challenge(challenge) == ROT_OK);
    CHECK(rotation_pop_new_challenge(other_challenge) == ROT_OK);

    /* The real holder of the rotated key proves it. */
    CHECK(rotation_pop_prove(work, veh_eph_pub, challenge, cert.rotated_pub,
                             proof) == ROT_OK);
    CHECK(rotation_pop_verify(veh_eph, cert.rotated_pub, challenge,
                              proof) == ROT_OK);

    /* A different private key derives a different secret and
     * its proof fails - copying the cert is not enough. */
    CHECK(rotation_working_keygen(&attacker, attacker_pub) == ROT_OK);
    CHECK(rotation_pop_prove(attacker, veh_eph_pub, challenge,
                             cert.rotated_pub, proof) == ROT_OK);
    CHECK(rotation_pop_verify(veh_eph, cert.rotated_pub, challenge,
                              proof) == ROT_ERR_POP);

    /* A genuine proof replayed against a fresh challenge fails:
     * proofs are bound to the handshake that asked for them. */
    CHECK(rotation_pop_prove(work, veh_eph_pub, challenge, cert.rotated_pub,
                             proof) == ROT_OK);
    CHECK(rotation_pop_verify(veh_eph, cert.rotated_pub, other_challenge,
                              proof) == ROT_ERR_POP);

    EVP_PKEY_free(attacker);
    EVP_PKEY_free(veh_eph);
    EVP_PKEY_free(work);
    EVP_PKEY_free(id);
}

static void test_status_strings(void)
{
    rotation_status_t codes[] = {
        ROT_OK, ROT_ERR_MALFORMED, ROT_ERR_IDENTITY, ROT_ERR_BAD_SIGNATURE,
        ROT_ERR_EXPIRED, ROT_ERR_EPOCH_REPLAY, ROT_ERR_POP, ROT_ERR_IO,
        ROT_ERR_CRYPTO
    };
    size_t i;
    for (i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
        CHECK(rotation_status_str(codes[i]) != NULL);
        CHECK(strlen(rotation_status_str(codes[i])) > 0);
    }
    CHECK(rotation_cert_verify(NULL, NULL, 0, 0) == ROT_ERR_MALFORMED);
}

int main(void)
{
    test_payload_format();
    test_valid_cert_and_commit();
    test_tamper_and_identity();
    test_expired();
    test_replay_and_restart();
    test_epoch_store_rules();
    test_proof_of_possession();
    test_status_strings();

    remove(STORE_PATH);
    remove(STORE_TMP);

    printf("test_auth: %d checks, %d failures\n", checks, failures);
    if (failures == 0) {
        printf("ALL TESTS PASSED\n");
        return 0;
    }
    return 1;
}
