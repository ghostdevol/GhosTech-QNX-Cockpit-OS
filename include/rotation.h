/*
 * rotation.h - owner-device key rotation for GhostScan QNX.
 *
 * Provenance: the scheme comes from the RotationCert code Daniel
 * supplied on 2026-11-21 (banked verbatim at
 * ~/workspace/hackathons/qnx-key-rotation-cert.c - that file is the
 * specimen and is NOT modified). This library is the production
 * form of the same scheme, with the four fixes from the same-day
 * review applied:
 *
 *   FIX 1 - fixed byte order. epoch and expires_at serialize
 *           BIG-ENDIAN in the signed payload, on every machine,
 *           forever. The payload layout below is a versioned byte
 *           format; a regression test asserts the exact bytes.
 *   FIX 2 - domain separation. The literal tag "ROTATIONv1" is
 *           the first field inside the signed payload, so an
 *           identity-key signature made for this scheme can never
 *           be replayed as a signature for any other purpose.
 *   FIX 3 - durable anti-replay. Verification runs against an
 *           epoch store (epoch_store.h) that persists last_epoch
 *           to disk atomically. A cert never verifies twice, not
 *           even across a restart.
 *   FIX 4 - proof of possession, decided and implemented (see
 *           "Proof of possession" below).
 *
 * The scheme: a long-term Ed25519 identity key is the root of
 * trust. Its private half NEVER leaves the owner's phone. The
 * identity key signs rotation certs; each cert binds a fresh
 * X25519 working public key and carries an epoch (a strictly
 * increasing anti-replay counter) and an expiry (Unix seconds).
 * The vehicle stores only the identity public key and the last
 * epoch it accepted. Rotation therefore never means re-pairing:
 * the phone mints a new working key, the identity key blesses
 * it, the vehicle checks the blessing and the epoch, done.
 *
 * Side split (who runs what):
 *   PHONE side   - rotation_identity_keygen (once, at pairing),
 *                  rotation_cert_create, rotation_pop_prove.
 *                  Holds every private key.
 *   VEHICLE side - rotation_cert_verify,
 *                  rotation_cert_verify_and_commit, the epoch
 *                  store, rotation_pop_verify. Holds no private
 *                  key except its per-handshake ephemeral.
 *
 * Proof of possession (FIX 4, the decision): X25519 keys cannot
 * sign, so a cert alone does not prove the presenter holds the
 * new working private key - anyone can copy a cert. The specimen
 * left this open. DECISION: possession is proven at the first
 * handshake after a rotation, explicitly, like this -
 *   1. The vehicle generates a fresh ephemeral X25519 keypair
 *      and a fresh 32-byte challenge, and sends both public
 *      values to the phone.
 *   2. The phone computes the X25519 shared secret between its
 *      new working private key and the vehicle's ephemeral
 *      public key, and answers
 *        proof = SHA-256("ROTATIONv1-POP" || challenge ||
 *                        shared_secret || new_working_pub)
 *   3. The vehicle derives the same secret from its ephemeral
 *      private key and the cert's working public key, recomputes
 *      the proof, and compares in constant time.
 * Only the holder of the working private key can produce the
 * secret, so only the holder can answer. The challenge is fresh
 * per handshake, so a recorded proof never replays. This makes
 * the specimen's "the first handshake proves it in practice"
 * into an explicit, testable step instead of an assumption.
 *
 * All functions are portable C99 except the OpenSSL EVP calls.
 * Time is a parameter (now, Unix seconds) everywhere it is
 * needed, so behaviour is identical on the bench and in tests.
 */
#ifndef ROTATION_H
#define ROTATION_H

#include <stddef.h>
#include <stdint.h>

#include <openssl/evp.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- sizes and tags ------------------------------------------- */

#define ROTATION_PUB_LEN        32  /* Ed25519 and X25519 raw keys */
#define ROTATION_SIG_LEN        64  /* Ed25519 signature           */
#define ROTATION_CHALLENGE_LEN  32
#define ROTATION_PROOF_LEN      32  /* SHA-256 output              */

/* Domain tag, first field of the signed payload (FIX 2). */
#define ROTATION_TAG            "ROTATIONv1"
#define ROTATION_TAG_LEN        10

/* Domain tag for the proof-of-possession hash (FIX 4). */
#define ROTATION_POP_TAG        "ROTATIONv1-POP"
#define ROTATION_POP_TAG_LEN    14

/* ---- the signed payload, byte format version 1 (FIX 1) -------- */
/*
 * Exactly 90 bytes, identical on every machine:
 *
 *   offset  size  field
 *   ------  ----  ---------------------------------------------
 *        0    10  domain tag "ROTATIONv1" (ASCII, no NUL)
 *       10     8  epoch      - uint64, BIG-ENDIAN
 *       18     8  expires_at - uint64, BIG-ENDIAN, Unix seconds
 *       26    32  identity public key (Ed25519, raw)
 *       58    32  rotated working public key (X25519, raw)
 *
 * Any future layout change is a new format version with a new
 * domain tag; version 1 bytes never change meaning.
 */
#define ROTATION_PAYLOAD_LEN            90
#define ROTATION_PAYLOAD_OFF_TAG         0
#define ROTATION_PAYLOAD_OFF_EPOCH      10
#define ROTATION_PAYLOAD_OFF_EXPIRES    18
#define ROTATION_PAYLOAD_OFF_IDENTITY   26
#define ROTATION_PAYLOAD_OFF_ROTATED    58

/* ---- result codes --------------------------------------------- */
/*
 * The specimen answered with a bool. A vehicle service needs to
 * know WHY a cert failed - the dash, the log, and the owner all
 * say different things for "expired" and for "replayed".
 */
typedef enum {
    ROT_OK = 0,
    ROT_ERR_MALFORMED,      /* NULL or undersized arguments          */
    ROT_ERR_IDENTITY,       /* cert names a different identity key   */
    ROT_ERR_BAD_SIGNATURE,  /* signature does not verify             */
    ROT_ERR_EXPIRED,        /* now >= expires_at                     */
    ROT_ERR_EPOCH_REPLAY,   /* epoch <= last accepted epoch          */
    ROT_ERR_POP,            /* proof of possession does not match    */
    ROT_ERR_IO,             /* epoch store read/write failure        */
    ROT_ERR_CRYPTO          /* OpenSSL itself failed                 */
} rotation_status_t;

/* Human-readable name for a status code. Never NULL. */
const char *rotation_status_str(rotation_status_t status);

/* ---- the certificate ------------------------------------------ */

typedef struct {
    uint64_t epoch;                          /* anti-replay counter */
    uint64_t expires_at;                     /* Unix seconds        */
    uint8_t  identity_pub[ROTATION_PUB_LEN]; /* Ed25519             */
    uint8_t  rotated_pub[ROTATION_PUB_LEN];  /* X25519              */
    uint8_t  signature[ROTATION_SIG_LEN];    /* Ed25519 over payload */
} rotation_cert_t;

/* Serialize the signed payload (format version 1, above). */
void rotation_cert_serialize_payload(const rotation_cert_t *cert,
                                     uint8_t out[ROTATION_PAYLOAD_LEN]);

/* ---- key generation ------------------------------------------- */

/*
 * Generate the long-term Ed25519 identity keypair (PHONE side,
 * once, at pairing). The private key in *out_priv is the root
 * secret of the whole scheme: it never leaves the phone.
 */
rotation_status_t rotation_identity_keygen(EVP_PKEY **out_priv,
                                           uint8_t pub_out[ROTATION_PUB_LEN]);

/* Generate a fresh X25519 working keypair. */
rotation_status_t rotation_working_keygen(EVP_PKEY **out_priv,
                                          uint8_t pub_out[ROTATION_PUB_LEN]);

/* ---- cert creation (PHONE side) ------------------------------- */

/*
 * Mint a rotation cert: generate a fresh working keypair, bind
 * its public key at the given epoch and expiry, and sign with
 * the identity key. The new working private key is returned in
 * *out_working_priv (it stays on the phone); the cert is what
 * travels to the vehicle.
 */
rotation_status_t rotation_cert_create(EVP_PKEY *identity_priv,
                                       uint64_t epoch,
                                       uint64_t expires_at,
                                       EVP_PKEY **out_working_priv,
                                       rotation_cert_t *out_cert);

/* ---- cert verification (VEHICLE side) ------------------------- */

/*
 * Pure verification against a caller-supplied last_epoch:
 * identity must match expected_identity_pub, epoch must be
 * strictly greater than last_epoch, the cert must be unexpired
 * at `now`, and the signature must verify. Touches no state;
 * use rotation_cert_verify_and_commit() for the real door.
 */
rotation_status_t rotation_cert_verify(const rotation_cert_t *cert,
                                       const uint8_t expected_identity_pub[ROTATION_PUB_LEN],
                                       uint64_t last_epoch,
                                       uint64_t now);

/*
 * The real door: verify against the epoch store, and on success
 * advance + durably persist the store to the cert's epoch
 * before returning ROT_OK. If persistence fails the result is
 * ROT_ERR_IO and the store is NOT advanced - an accepted cert
 * that a restart would forget is never reported as accepted.
 * Defined in epoch_store.h's companion implementation; declared
 * here so callers need one header for the whole verify flow.
 */
struct epoch_store;
rotation_status_t rotation_cert_verify_and_commit(const rotation_cert_t *cert,
                                                  const uint8_t expected_identity_pub[ROTATION_PUB_LEN],
                                                  struct epoch_store *store,
                                                  uint64_t now);

/* ---- proof of possession (FIX 4) ------------------------------ */

/* VEHICLE side: mint a fresh 32-byte challenge. */
rotation_status_t rotation_pop_new_challenge(uint8_t challenge_out[ROTATION_CHALLENGE_LEN]);

/*
 * PHONE side: answer a challenge. working_priv is the rotated
 * working private key from rotation_cert_create();
 * vehicle_eph_pub is the vehicle's ephemeral X25519 public key
 * for this handshake; new_pub is the cert's rotated public key
 * (working_priv's own public half).
 */
rotation_status_t rotation_pop_prove(EVP_PKEY *working_priv,
                                     const uint8_t vehicle_eph_pub[ROTATION_PUB_LEN],
                                     const uint8_t challenge[ROTATION_CHALLENGE_LEN],
                                     const uint8_t new_pub[ROTATION_PUB_LEN],
                                     uint8_t proof_out[ROTATION_PROOF_LEN]);

/*
 * VEHICLE side: check a proof. vehicle_eph_priv is the
 * ephemeral private key matching the public key sent to the
 * phone; new_pub is the rotated public key from the accepted
 * cert. Returns ROT_OK or ROT_ERR_POP.
 */
rotation_status_t rotation_pop_verify(EVP_PKEY *vehicle_eph_priv,
                                      const uint8_t new_pub[ROTATION_PUB_LEN],
                                      const uint8_t challenge[ROTATION_CHALLENGE_LEN],
                                      const uint8_t proof[ROTATION_PROOF_LEN]);

#ifdef __cplusplus
}
#endif

#endif /* ROTATION_H */
