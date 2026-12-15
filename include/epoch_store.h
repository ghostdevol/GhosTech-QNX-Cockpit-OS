/*
 * epoch_store.h - durable last-epoch storage for key rotation.
 *
 * FIX 3 of the RotationCert review (2026-11-21): the anti-replay
 * check is only as real as its memory. If last_epoch lives in
 * RAM, a restart forgets it and yesterday's cert verifies again.
 * This module is the memory: one uint64 in one small file,
 * written atomically, read back at startup.
 *
 * File format: the epoch as decimal ASCII followed by a newline
 * (e.g. "42\n"). Human-readable on purpose - a tech with a shell
 * can see the anti-replay state of a vehicle service without a
 * tool. Anything else in the file is corruption.
 *
 * Failure posture: FAIL CLOSED. A missing file is a fresh
 * vehicle (last_epoch 0, not an error). A file that exists but
 * does not parse is ROT_ERR_IO - the store never silently resets
 * to 0, because a silent reset is a replay window. Likewise a
 * failed write reports ROT_ERR_IO and leaves the in-memory value
 * untouched, so the caller never believes an epoch was recorded
 * when it was not.
 *
 * Writes are atomic: serialize to "<path>.tmp", fflush + fsync,
 * then rename() over the real path. A crash mid-write leaves
 * either the old epoch or the new one, never a torn file.
 *
 * VEHICLE side only. The phone never touches this module.
 * Portable C99 + POSIX fsync/rename (QNX is POSIX; the host
 * tests run on Linux).
 */
#ifndef EPOCH_STORE_H
#define EPOCH_STORE_H

#include <stdint.h>

#include "rotation.h"

#ifdef __cplusplus
extern "C" {
#endif

#define EPOCH_STORE_PATH_MAX 256

typedef struct epoch_store {
    char     path[EPOCH_STORE_PATH_MAX];
    uint64_t last_epoch;
} epoch_store_t;

/*
 * Open the store at `path` and load the persisted epoch.
 * Missing file -> last_epoch 0, ROT_OK. Corrupt file or any
 * other read failure -> ROT_ERR_IO (fail closed) and the
 * store is left with last_epoch 0 but must not be trusted;
 * callers treat any non-ROT_OK open as "do not accept certs".
 */
rotation_status_t epoch_store_open(epoch_store_t *store, const char *path);

/* The last accepted epoch (0 if none was ever recorded). */
uint64_t epoch_store_last(const epoch_store_t *store);

/*
 * Advance the store to new_epoch and persist it atomically.
 * new_epoch must be strictly greater than the current value;
 * anything else is ROT_ERR_EPOCH_REPLAY. On ROT_OK the value is
 * on disk (fsync before rename) AND in memory. On any failure
 * the in-memory value is unchanged.
 */
rotation_status_t epoch_store_commit(epoch_store_t *store, uint64_t new_epoch);

#ifdef __cplusplus
}
#endif

#endif /* EPOCH_STORE_H */
