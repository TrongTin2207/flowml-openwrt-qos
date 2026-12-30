#ifndef WINDOW_CSV_H
#define WINDOW_CSV_H
#include <stdio.h>
#include <inttypes.h>
#include "flow_contract.h"

static inline int csv_valid_n(unsigned n)
{
    return n == 8 || n == 16 || n == 32 || n == 64 || n == 128;
}

/* Deterministic numeric flow identifier for identical canonical tuple.
 * Not collision proof; generation timestamp prevents normal same-tuple reuse collisions.
 */
static inline uint64_t csv_flow_id(const struct flow_key *key)
{
    const unsigned char *bytes = (const unsigned char *)key;
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i=0; i<sizeof(*key); ++i) {
        hash ^= bytes[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}
static inline uint64_t csv_generation_flow_id(const struct flow_window_key *key)
{
    uint64_t hash=csv_flow_id(&key->flow);
    uint64_t epoch=key->segment_started_ns;
    for (unsigned i=0;i<8;i++) {
        hash ^= (uint8_t)(epoch & 0xffU);
        hash *= UINT64_C(1099511628211);
        epoch >>= 8;
    }
    return hash;
}

static inline int csv_header(FILE *f, unsigned n)
{
    if (!csv_valid_n(n)) return -1;
    if (fprintf(f,"file,category,app,platform,flow_id,subflow_idx,num_packets") < 0) return -1;
    for (unsigned i=1;i<=n;++i) if (fprintf(f,",len_%u",i)<0) return -1;
    for (unsigned i=1;i<=n;++i) if (fprintf(f,",iat_%u",i)<0) return -1;
    for (unsigned i=1;i<=n;++i) if (fprintf(f,",dir_%u",i)<0) return -1;
    return fputc('\n',f) == EOF ? -1 : 0;
}

/* The offline `num_packets` is FINAL full-flow length, unknown at emission.
 * Emit blank rather than incorrectly substituting observed_packets.
 * Timestamps are monotonic nanoseconds, converted to IAT seconds at 1us
 * resolution; iat_1 is always 0, including subsequent windows.
 */
static inline int csv_record(FILE *f, const char *run_id,
                             const struct flow_window_key *k,
                             const struct flow_window_record *v,
                             unsigned required_n)
{
    if (!csv_valid_n(required_n) || v->version != FLOW_ABI_VERSION ||
        v->n != required_n) return -1;
    if (!run_id || !*run_id) run_id="live";
    /* run_id must be a CSV-safe token (set via CLI and checked there). */
    if (fprintf(f,"%s,,,,%" PRIu64 ",%" PRIu64 ",",
                run_id,csv_generation_flow_id(k),(uint64_t)k->index)<0) return -1;
    for (unsigned i=0;i<required_n;++i)
        if (fprintf(f,",%" PRIu32,v->packets[i].len_bytes)<0) return -1;
    for (unsigned i=0;i<required_n;++i) {
        uint64_t us=0;
        if (i && v->packets[i].ts_ns >= v->packets[i-1].ts_ns)
            us=(v->packets[i].ts_ns-v->packets[i-1].ts_ns+500)/1000;
        if (fprintf(f,",%" PRIu64 ".%06" PRIu64,us/1000000,us%1000000)<0) return -1;
    }
    for (unsigned i=0;i<required_n;++i)
        if (fprintf(f,",%u",(unsigned)v->packets[i].direction)<0) return -1;
    return fputc('\n',f) == EOF ? -1 : 0;
}
#endif
