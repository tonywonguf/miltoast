#ifndef MILTOAST_SNAPSHOT_H
#define MILTOAST_SNAPSHOT_H

#include "miltoast.h"
#include <stdint.h>

/* Private durable-state codec; not part of the public C ABI. */
bool mt_snapshot_encode(const mt_db *db, uint8_t **out, size_t *length);
mt_db *mt_snapshot_decode(const uint8_t *data, size_t length);

#endif
