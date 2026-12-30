#ifndef BPF_HELPERS_STUB_H
#define BPF_HELPERS_STUB_H
/* Header-only compile check for host. NOT a real BPF/libbpf runtime. */
#define SEC(s) __attribute__((section(s), used))
#define __uint(name, value) int (*name)[value]
#define __type(name, value) value *name
static void *(*bpf_map_lookup_elem)(const void *, const void *) __attribute__((unused)) = (void *)1;
static long (*bpf_map_update_elem)(const void *, const void *, const void *, unsigned long) __attribute__((unused)) = (void *)2;
static unsigned long long (*bpf_ktime_get_ns)(void) __attribute__((unused)) = (void *)3;
static void (*bpf_spin_lock)(struct bpf_spin_lock *) __attribute__((unused)) = (void *)4;
static void (*bpf_spin_unlock)(struct bpf_spin_lock *) __attribute__((unused)) = (void *)5;
static long (*bpf_map_pop_elem)(const void *, void *) __attribute__((unused)) = (void *)87;
static long (*bpf_map_delete_elem)(const void *, const void *) __attribute__((unused)) = (void *)3;
#endif
