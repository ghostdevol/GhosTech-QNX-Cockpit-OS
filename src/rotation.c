/*
 * rotation.c - owner-device key rotation: cert creation,
 * verification, and proof of possession.
 *
 * See rotation.h for the scheme, the byte format, the side
 * split, and the four review fixes this file implements
 * (FIX 1 big-endian payload, FIX 2 domain tag, FIX 4 proof of
 * possession; FIX 3 lives in epoch_store.c and in
 * rotation_cert_verify_and_commit() below).
 */
#include "rotation.h"
#include "epoch_store.h"

#include <string.h>

#include <openssl/crypto.h>
#include <openssl/rand.h>

/* ---- big-endian helpers (FIX 1) ------------------------------- */

static void store_be64(uint8_t out[8], uint64_t v)
{
    int i;
    for (i = 7; i >= 0; i--) {
        out[i] = (uint8_t)(v & 0xffu);
        v >>= 8;
    }
}

/* ---- status names --------------------------------------------- */

const char *rotation_status_str(rotation_status_t status)
{
    switch (status) {
    case ROT_OK:                return "ok";
    case ROT_ERR_MALFORMED:     return "malformed";
    case ROT_ERR_IDENTITY:      return "identity mismatch";
    case ROT_ERR_BAD_SIGNATURE: return "bad signature";
    case ROT_ERR_EXPIRED:       return "expired";
    case ROT_ERR_EPOCH_REPLAY:  return "epoch replay";
    case ROT_ERR_POP:           return "proof of possession mismatch";
    case ROT_ERR_IO:            return "epoch store io failure";
    case ROT_ERR_CRYPTO:        return "crypto failure";
    }
    return "unknown status";
}

/* ---- key generation ------------------------------------------- */

static rotation_status_t keygen_raw(int type, EVP_PKEY **out_priv,
                                    uint8_t pub_out[ROTATION_PUB_LEN])
{
    EVP_PKEY_CTX *ctx;
    size_t len = ROTATION_PUB_LEN;

    if (out_priv == NULL || pub_out == NULL) {
        return ROT_ERR_MALFORMED;
    }
    *out_priv = NULL;

    ctx = EVP_PKEY_CTX_new_id(type, NULL);
    if (ctx == NULL) {
        return ROT_ERR_CRYPTO;
    }
    if (EVP_PKEY_keygen_init(ctx) <= 0 ||
        EVP_PKEY_keygen(ctx, out_priv) <= 0) {
        EVP_PKEY_CTX_free(ctx);
        return ROT_ERR_CRYPTO;
    }
    EVP_PKEY_CTX_free(ctx);

    if (EVP_PKEY_get_raw_public_key(*out_priv, pub_out, &len) != 1 ||
        len != ROTATION_PUB_LEN) {
        EVP_PKEY_free(*out_priv);
        *out_priv = NULL;
        return ROT_ERR_CRYPTO;
    }
    return ROT_OK;
}

rotation_status_t rotation_identity_keygen(EVP_PKEY **out_priv,
                                           uint8_t pub_out[ROTATION_PUB_LEN])
{
    return keygen_raw(EVP_PKEY_ED25519, out_priv, pub_out);
}

rotation_status_t rotation_working_keygen(EVP_PKEY **out_priv,
                                          uint8_t pub_out[ROTATION_PUB_LEN])
{
    return keygen_raw(EVP_PKEY_X25519, out_priv, pub_out);
}

/* ---- payload serialization (FIX 1 + FIX 2) --------------------- */

void rotation_cert_serialize_payload(const rotation_cert_t *cert,
                                     uint8_t out[ROTATION_PAYLOAD_LEN])
{
    memcpy(out + ROTATION_PAYLOAD_OFF_TAG, ROTATION_TAG, ROTATION_TAG_LEN);
    store_be64(out + ROTATION_PAYLOAD_OFF_EPOCH, cert->epoch);
    store_be64(out + ROTATION_PAYLOAD_OFF_EXPIRES, cert->expires_at);
    memcpy(out + ROTATION_PAYLOAD_OFF_IDENTITY, cert->identity_pub,
           ROTATION_PUB_LEN);
    memcpy(out + ROTATION_PAYLOAD_OFF_ROTATED, cert->rotated_pub,
           ROTATION_PUB_LEN);
}

/* ---- cert creation (phone side) -------------------------------- */

rotation_status_t rotation_cert_create(EVP_PKEY *identity_priv,
                                       uint64_t epoch,
                                       uint64_t expires_at,
                                       EVP_PKEY **out_working_priv,
                                       rotation_cert_t *out_cert)
{
    uint8_t payload[ROTATION_PAYLOAD_LEN];
    size_t id_len = ROTATION_PUB_LEN;
    size_t sig_len = ROTATION_SIG_LEN;
    EVP_MD_CTX *mdctx;
    rotation_status_t st;

    if (identity_priv == NULL || out_working_priv == NULL || out_cert == NULL) {
        return ROT_ERR_MALFORMED;
    }
    memset(out_cert, 0, sizeof(*out_cert));

    if (EVP_PKEY_get_raw_public_key(identity_priv, out_cert->identity_pub,
                                    &id_len) != 1 ||
        id_len != ROTATION_PUB_LEN) {
        return ROT_ERR_CRYPTO;
    }

    st = rotation_working_keygen(out_working_priv, out_cert->rotated_pub);
    if (st != ROT_OK) {
        return st;
    }

    out_cert->epoch = epoch;
    out_cert->expires_at = expires_at;
    rotation_cert_serialize_payload(out_cert, payload);

    mdctx = EVP_MD_CTX_new();
    if (mdctx == NULL) {
        EVP_PKEY_free(*out_working_priv);
        *out_working_priv = NULL;
        return ROT_ERR_CRYPTO;
    }
    /* Ed25519 signs the message directly: digest is NULL. */
    if (EVP_DigestSignInit(mdctx, NULL, NULL, NULL, identity_priv) != 1 ||
        EVP_DigestSign(mdctx, out_cert->signature, &sig_len,
                       payload, ROTATION_PAYLOAD_LEN) != 1 ||
        sig_len != ROTATION_SIG_LEN) {
        EVP_MD_CTX_free(mdctx);
        EVP_PKEY_free(*out_working_priv);
        *out_working_priv = NULL;
        return ROT_ERR_CRYPTO;
    }
    EVP_MD_CTX_free(mdctx);
    return ROT_OK;
}

/* ---- cert verification (vehicle side) -------------------------- */

rotation_status_t rotation_cert_verify(const rotation_cert_t *cert,
                                       const uint8_t expected_identity_pub[ROTATION_PUB_LEN],
                                       uint64_t last_epoch,
                                       uint64_t now)
{
    uint8_t payload[ROTATION_PAYLOAD_LEN];
    EVP_PKEY *id_pub;
    EVP_MD_CTX *mdctx;
    int ok;

    if (cert == NULL || expected_identity_pub == NULL) {
        return ROT_ERR_MALFORMED;
    }

    /* Cheap structural checks before any cryptography, in the
     * order a log reader wants: whose cert is this, is it a
     * replay, is it stale - then, is the signature real. */
    if (memcmp(cert->identity_pub, expected_identity_pub,
               ROTATION_PUB_LEN) != 0) {
        return ROT_ERR_IDENTITY;
    }
    if (cert->epoch <= last_epoch) {
        return ROT_ERR_EPOCH_REPLAY;
    }
    if (now >= cert->expires_at) {
        return ROT_ERR_EXPIRED;
    }

    rotation_cert_serialize_payload(cert, payload);

    id_pub = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, NULL,
                                         expected_identity_pub,
                                         ROTATION_PUB_LEN);
    if (id_pub == NULL) {
        return ROT_ERR_CRYPTO;
    }
    mdctx = EVP_MD_CTX_new();
    if (mdctx == NULL) {
        EVP_PKEY_free(id_pub);
        return ROT_ERR_CRYPTO;
    }
    ok = EVP_DigestVerifyInit(mdctx, NULL, NULL, NULL, id_pub) == 1 &&
         EVP_DigestVerify(mdctx, cert->signature, ROTATION_SIG_LEN,
                          payload, ROTATION_PAYLOAD_LEN) == 1;
    EVP_MD_CTX_free(mdctx);
    EVP_PKEY_free(id_pub);
    return ok ? ROT_OK : ROT_ERR_BAD_SIGNATURE;
}

rotation_status_t rotation_cert_verify_and_commit(const rotation_cert_t *cert,
                                                  const uint8_t expected_identity_pub[ROTATION_PUB_LEN],
                                                  epoch_store_t *store,
                                                  uint64_t now)
{
    rotation_status_t st;

    if (cert == NULL || store == NULL) {
        return ROT_ERR_MALFORMED;
    }
    st = rotation_cert_verify(cert, expected_identity_pub,
                              epoch_store_last(store), now);
    if (st != ROT_OK) {
        return st;
    }
    /* Persist first, celebrate second: epoch_store_commit only
     * advances the in-memory value after the write is durable,
     * so an ROT_ERR_IO here means the cert was NOT accepted. */
    return epoch_store_commit(store, cert->epoch);
}

/* ---- proof of possession (FIX 4) ------------------------------- */

/* X25519 derive: our private key + peer raw public key -> secret. */
static rotation_status_t x25519_derive(EVP_PKEY *priv,
                                       const uint8_t peer_pub[ROTATION_PUB_LEN],
                                       uint8_t secret_out[ROTATION_PUB_LEN])
{
    EVP_PKEY *peer;
    EVP_PKEY_CTX *ctx;
    size_t len = ROTATION_PUB_LEN;

    peer = EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, NULL, peer_pub,
                                       ROTATION_PUB_LEN);
    if (peer == NULL) {
        return ROT_ERR_CRYPTO;
    }
    ctx = EVP_PKEY_CTX_new(priv, NULL);
    if (ctx == NULL) {
        EVP_PKEY_free(peer);
        return ROT_ERR_CRYPTO;
    }
    if (EVP_PKEY_derive_init(ctx) <= 0 ||
        EVP_PKEY_derive_set_peer(ctx, peer) <= 0 ||
        EVP_PKEY_derive(ctx, secret_out, &len) <= 0 ||
        len != ROTATION_PUB_LEN) {
        EVP_PKEY_CTX_free(ctx);
        EVP_PKEY_free(peer);
        return ROT_ERR_CRYPTO;
    }
    EVP_PKEY_CTX_free(ctx);
    EVP_PKEY_free(peer);
    return ROT_OK;
}

/* proof = SHA-256(POP tag || challenge || shared secret || new pub) */
static rotation_status_t pop_hash(const uint8_t challenge[ROTATION_CHALLENGE_LEN],
                                  const uint8_t secret[ROTATION_PUB_LEN],
                                  const uint8_t new_pub[ROTATION_PUB_LEN],
                                  uint8_t proof_out[ROTATION_PROOF_LEN])
{
    EVP_MD_CTX *mdctx = EVP_MD_CTX_new();
    unsigned int len = 0;
    int ok;

    if (mdctx == NULL) {
        return ROT_ERR_CRYPTO;
    }
    ok = EVP_DigestInit_ex(mdctx, EVP_sha256(), NULL) == 1 &&
         EVP_DigestUpdate(mdctx, ROTATION_POP_TAG, ROTATION_POP_TAG_LEN) == 1 &&
         EVP_DigestUpdate(mdctx, challenge, ROTATION_CHALLENGE_LEN) == 1 &&
         EVP_DigestUpdate(mdctx, secret, ROTATION_PUB_LEN) == 1 &&
         EVP_DigestUpdate(mdctx, new_pub, ROTATION_PUB_LEN) == 1 &&
         EVP_DigestFinal_ex(mdctx, proof_out, &len) == 1 &&
         len == ROTATION_PROOF_LEN;
    EVP_MD_CTX_free(mdctx);
    return ok ? ROT_OK : ROT_ERR_CRYPTO;
}

rotation_status_t rotation_pop_new_challenge(uint8_t challenge_out[ROTATION_CHALLENGE_LEN])
{
    if (challenge_out == NULL) {
        return ROT_ERR_MALFORMED;
    }
    return RAND_bytes(challenge_out, ROTATION_CHALLENGE_LEN) == 1
               ? ROT_OK
               : ROT_ERR_CRYPTO;
}

rotation_status_t rotation_pop_prove(EVP_PKEY *working_priv,
                                     const uint8_t vehicle_eph_pub[ROTATION_PUB_LEN],
                                     const uint8_t challenge[ROTATION_CHALLENGE_LEN],
                                     const uint8_t new_pub[ROTATION_PUB_LEN],
                                     uint8_t proof_out[ROTATION_PROOF_LEN])
{
    uint8_t secret[ROTATION_PUB_LEN];
    rotation_status_t st;

    if (working_priv == NULL || vehicle_eph_pub == NULL ||
        challenge == NULL || new_pub == NULL || proof_out == NULL) {
        return ROT_ERR_MALFORMED;
    }
    st = x25519_derive(working_priv, vehicle_eph_pub, secret);
    if (st != ROT_OK) {
        return st;
    }
    st = pop_hash(challenge, secret, new_pub, proof_out);
    OPENSSL_cleanse(secret, sizeof(secret));
    return st;
}

rotation_status_t rotation_pop_verify(EVP_PKEY *vehicle_eph_priv,
                                      const uint8_t new_pub[ROTATION_PUB_LEN],
                                      const uint8_t challenge[ROTATION_CHALLENGE_LEN],
                                      const uint8_t proof[ROTATION_PROOF_LEN])
{
    uint8_t secret[ROTATION_PUB_LEN];
    uint8_t expected[ROTATION_PROOF_LEN];
    rotation_status_t st;

    if (vehicle_eph_priv == NULL || new_pub == NULL ||
        challenge == NULL || proof == NULL) {
        return ROT_ERR_MALFORMED;
    }
    st = x25519_derive(vehicle_eph_priv, new_pub, secret);
    if (st != ROT_OK) {
        return st;
    }
    st = pop_hash(challenge, secret, new_pub, expected);
    OPENSSL_cleanse(secret, sizeof(secret));
    if (st != ROT_OK) {
        return st;
    }
    /* Constant time: a proof comparison must not leak how many
     * leading bytes were right. */
    return CRYPTO_memcmp(expected, proof, ROTATION_PROOF_LEN) == 0
               ? ROT_OK
               : ROT_ERR_POP;
}
