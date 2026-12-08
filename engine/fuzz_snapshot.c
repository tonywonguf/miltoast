/* libFuzzer target for the private snapshot decoder (bytes from disk or peers). */
#include "miltoast.h"
#include "miltoast_snapshot.h"
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    mt_db *db = mt_snapshot_decode(data, size);
    if (!db) return 0;
    /* A decoded database must encode again and decode to the same bytes. */
    uint8_t *first = NULL, *second = NULL;
    size_t first_len = 0, second_len = 0;
    if (!mt_snapshot_encode(db, &first, &first_len)) abort();
    mt_db *again = mt_snapshot_decode(first, first_len);
    if (!again || !mt_snapshot_encode(again, &second, &second_len)) abort();
    if (first_len != second_len) abort();
    for (size_t i = 0; i < first_len; ++i) if (first[i] != second[i]) abort();
    free(first);
    free(second);
    mt_free(again);
    mt_free(db);
    return 0;
}
