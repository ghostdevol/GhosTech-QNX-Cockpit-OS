/*
 * epoch_store.c - durable last-epoch storage (FIX 3).
 *
 * See epoch_store.h for the format and the fail-closed posture.
 * Implementation notes: the file is tiny, so load is a single
 * fread + strict parse; save is write-temp, fsync, rename.
 */
#define _POSIX_C_SOURCE 200809L

#include "epoch_store.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

rotation_status_t epoch_store_open(epoch_store_t *store, const char *path)
{
    FILE *f;
    char buf[32];
    size_t n;
    size_t i;
    char *end = NULL;
    unsigned long long v;

    if (store == NULL || path == NULL) {
        return ROT_ERR_MALFORMED;
    }
    store->last_epoch = 0;
    if (strlen(path) >= sizeof(store->path)) {
        return ROT_ERR_MALFORMED;
    }
    strcpy(store->path, path);

    f = fopen(path, "r");
    if (f == NULL) {
        /* A missing file is a fresh vehicle, not an error.
         * Anything else (permissions, io) fails closed. */
        return errno == ENOENT ? ROT_OK : ROT_ERR_IO;
    }
    n = fread(buf, 1, sizeof(buf) - 1, f);
    if (ferror(f)) {
        fclose(f);
        return ROT_ERR_IO;
    }
    fclose(f);
    buf[n] = '\0';

    /* Strict parse: digits, then at most one trailing newline,
     * then end. Anything else is corruption - fail closed,
     * never guess, never reset. */
    i = 0;
    while (buf[i] >= '0' && buf[i] <= '9') {
        i++;
    }
    if (i == 0 ||
        (buf[i] != '\0' && !(buf[i] == '\n' && buf[i + 1] == '\0'))) {
        return ROT_ERR_IO;
    }
    errno = 0;
    v = strtoull(buf, &end, 10);
    if (errno != 0 || end == buf) {
        return ROT_ERR_IO;
    }
    store->last_epoch = (uint64_t)v;
    return ROT_OK;
}

uint64_t epoch_store_last(const epoch_store_t *store)
{
    return store == NULL ? 0 : store->last_epoch;
}

rotation_status_t epoch_store_commit(epoch_store_t *store, uint64_t new_epoch)
{
    char tmp_path[EPOCH_STORE_PATH_MAX + 8];
    FILE *f;
    int written;

    if (store == NULL) {
        return ROT_ERR_MALFORMED;
    }
    if (new_epoch <= store->last_epoch) {
        return ROT_ERR_EPOCH_REPLAY;
    }
    if (snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", store->path) >=
        (int)sizeof(tmp_path)) {
        return ROT_ERR_MALFORMED;
    }

    f = fopen(tmp_path, "w");
    if (f == NULL) {
        return ROT_ERR_IO;
    }
    written = fprintf(f, "%llu\n", (unsigned long long)new_epoch);
    if (written < 0 || fflush(f) != 0 || fsync(fileno(f)) != 0) {
        fclose(f);
        remove(tmp_path);
        return ROT_ERR_IO;
    }
    if (fclose(f) != 0) {
        remove(tmp_path);
        return ROT_ERR_IO;
    }
    /* rename() is atomic on POSIX: a crash leaves the old epoch
     * or the new one, never a torn file. Only after the durable
     * write does the in-memory value move. */
    if (rename(tmp_path, store->path) != 0) {
        remove(tmp_path);
        return ROT_ERR_IO;
    }
    store->last_epoch = new_epoch;
    return ROT_OK;
}
