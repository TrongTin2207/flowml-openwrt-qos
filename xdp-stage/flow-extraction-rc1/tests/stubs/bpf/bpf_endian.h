#ifndef BPF_ENDIAN_STUB_H
#define BPF_ENDIAN_STUB_H
#define bpf_htons(x) __builtin_bswap16(x)
#define bpf_ntohs(x) __builtin_bswap16(x)
#endif
