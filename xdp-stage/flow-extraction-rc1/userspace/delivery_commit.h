#ifndef DELIVERY_COMMIT_H
#define DELIVERY_COMMIT_H
/*
 * At-least-once BPF window delivery. The map is the in-kernel pending queue.
 * 1. An immutable published record is read without removing it.
 * 2. All selected CSV records are appended to the destination.
 * 3. The CSV is flushed and fdatasync/fsync completes.
 * 4. ONLY THEN do we delete exactly those keys from the BPF map.
 *
 * A crash between step 3 and 4 causes replay duplicates. Downstream MUST
 * deduplicate by (file/run_id, generation flow_id, subflow_idx); this scheme
 * does not promise exactly-once delivery. A crash during CSV writing may leave
 * an incomplete tail, which the exporter repairs on restart.
 */
#include <stddef.h>
#include <stdint.h>
#include "window_order.h"

typedef int (*delivery_emit_fn)(void *ctx, const struct queued_window *w);
typedef int (*delivery_sync_fn)(void *ctx);
typedef int (*delivery_delete_fn)(void *ctx, const struct flow_window_key *key);
struct delivery_ops {
    void *ctx;
    delivery_emit_fn emit;
    delivery_sync_fn sync;
    delivery_delete_fn remove;
};
/* Returns 0 on success; negative on failed write/sync/delete, leaving any
 * not-yet-deleted entries in map. committed may be updated before a failure.
 */
static inline int delivery_commit_batch(struct queued_window *rows, size_t count,
                                        const struct delivery_ops *ops,
                                        uint64_t *committed)
{
    if (!ops || !ops->emit || !ops->sync || !ops->remove) return -1;
    for(size_t i=0;i<count;i++) {
        if (ops->emit(ops->ctx, &rows[i]) != 0) return -2;
    }
    if (count && ops->sync(ops->ctx) != 0) return -3;
    for(size_t i=0;i<count;i++) {
        if (ops->remove(ops->ctx, &rows[i].key) != 0) return -4;
        if(committed) ++*committed;
    }
    return 0;
}
#endif
