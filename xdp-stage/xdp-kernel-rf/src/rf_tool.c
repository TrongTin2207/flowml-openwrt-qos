/* rf_tool: nap model RFK1 vao map ghim, va xuat ket qua phan loai trong kernel ra CSV.
 * Chi dung syscall bpf (khong can libbpf) de bien dich tinh tren Pi nhu rf_agent.
 *   rf_tool load <maps_dir> <model.rfk>
 *   rf_tool dump <maps_dir> [--features]   -> CSV ra stdout
 *   rf_tool count <maps_dir>
 */
#include <errno.h>
#include <linux/bpf.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <arpa/inet.h>

#define RF_NC 5
#define RF_NF 20
struct rf_node { int32_t feat, left, right; uint32_t pad; int64_t thr; uint32_t val[RF_NC]; uint32_t pad2; };
struct rf_meta { uint32_t n_trees, n_nodes, root[16]; };
struct rf_result { uint64_t t_first, t_last, t_done, sum[RF_NC]; int64_t V[RF_NF]; uint32_t cls, status; };
/* khop flow_contract.h: struct flow_endpoint { __be32 ip_be; __u16 port; __u16 pad; } x2 + proto + pad */
struct ep { uint32_t ip_be; uint16_t port; uint16_t pad; };
struct flow_key { struct ep a, b; uint8_t proto; uint8_t pad[7]; };
static const char *CLS[RF_NC] = {"Background", "Game", "RTVideo", "VStream", "Voice"};
static const char *FN[RF_NF] = {"len_min","len_max","len_mean","len_std","len_p25","len_p75","len_skew","len_kurt",
    "iat_min","iat_max","iat_mean","iat_std","iat_p25","iat_p75","iat_skew","iat_kurt",
    "fwd_ratio","fwd_bytes_ratio","duration","rate"};

static long sys_bpf(int cmd, union bpf_attr *a) { return syscall(__NR_bpf, cmd, a, sizeof(*a)); }
static int obj_get(const char *path)
{
    union bpf_attr a; memset(&a, 0, sizeof a); a.pathname = (uint64_t)(uintptr_t)path;
    int fd = (int)sys_bpf(BPF_OBJ_GET, &a);
    if (fd < 0) fprintf(stderr, "LOI mo %s: %s\n", path, strerror(errno));
    return fd;
}
static int upd(int fd, const void *k, const void *v)
{
    union bpf_attr a; memset(&a, 0, sizeof a);
    a.map_fd = fd; a.key = (uint64_t)(uintptr_t)k; a.value = (uint64_t)(uintptr_t)v; a.flags = BPF_ANY;
    return (int)sys_bpf(BPF_MAP_UPDATE_ELEM, &a);
}
static int look(int fd, const void *k, void *v)
{
    union bpf_attr a; memset(&a, 0, sizeof a);
    a.map_fd = fd; a.key = (uint64_t)(uintptr_t)k; a.value = (uint64_t)(uintptr_t)v;
    return (int)sys_bpf(BPF_MAP_LOOKUP_ELEM, &a);
}
static int next(int fd, const void *k, void *nk)
{
    union bpf_attr a; memset(&a, 0, sizeof a);
    a.map_fd = fd; a.key = (uint64_t)(uintptr_t)k; a.next_key = (uint64_t)(uintptr_t)nk;
    return (int)sys_bpf(BPF_MAP_GET_NEXT_KEY, &a);
}
static int path_fd(const char *dir, const char *name)
{
    char p[512]; snprintf(p, sizeof p, "%s/%s", dir, name); return obj_get(p);
}

static int cmd_load(const char *dir, const char *model)
{
    int fdn = path_fd(dir, "rf_nodes"), fdm = path_fd(dir, "rf_meta");
    if (fdn < 0 || fdm < 0) return 1;
    FILE *f = fopen(model, "rb"); if (!f) { perror(model); return 1; }
    char mg[4]; struct rf_meta mt; memset(&mt, 0, sizeof mt);
    if (fread(mg, 1, 4, f) != 4 || memcmp(mg, "RFK1", 4)) { fprintf(stderr, "LOI: khong phai RFK1\n"); return 1; }
    if (fread(&mt.n_trees, 4, 1, f) != 1 || fread(&mt.n_nodes, 4, 1, f) != 1 || fread(mt.root, 4, 16, f) != 16) { fprintf(stderr, "LOI doc dau tep\n"); return 1; }
    if (mt.n_trees == 0 || mt.n_trees > 16 || mt.n_nodes == 0 || mt.n_nodes > 65536) { fprintf(stderr, "LOI: model khong hop le\n"); return 1; }
    /* xoa meta truoc: trong luc nap, kernel thay n_trees = 0 -> bo qua phan loai (status 5) */
    struct rf_meta empty; memset(&empty, 0, sizeof empty); uint32_t z = 0;
    if (upd(fdm, &z, &empty)) { perror("meta"); return 1; }
    struct rf_node nd;
    for (uint32_t i = 0; i < mt.n_nodes; i++) {
        if (fread(&nd, sizeof nd, 1, f) != 1) { fprintf(stderr, "LOI: thieu nut %u\n", i); return 1; }
        if (upd(fdn, &i, &nd)) { fprintf(stderr, "LOI ghi nut %u: %s\n", i, strerror(errno)); return 1; }
    }
    fclose(f);
    if (upd(fdm, &z, &mt)) { perror("meta"); return 1; }
    printf("OK nap model: %u cay, %u nut\n", mt.n_trees, mt.n_nodes);
    return 0;
}

static void ipstr(uint32_t be, char *o) { struct in_addr a; a.s_addr = be; strcpy(o, inet_ntoa(a)); }

static int cmd_dump(const char *dir, int feats, int count_only)
{
    int fd = path_fd(dir, "flow_class"); if (fd < 0) return 1;
    struct flow_key k, nk; struct rf_result r; int first = 1, n = 0;
    if (!count_only) {
        printf("a_ip,a_port,b_ip,b_port,proto,cls,label,p_max,p0,p1,p2,p3,p4,t_first_ns,t_last_ns,t_done_ns,wait_us,classify_us,status");
        if (feats) for (int i = 0; i < RF_NF; i++) printf(",%s", FN[i]);
        printf("\n");
    }
    while (next(fd, first ? NULL : &k, &nk) == 0) {
        first = 0; k = nk;
        if (look(fd, &k, &r)) continue;
        n++;
        if (count_only) continue;
        char a[32], b[32]; ipstr(k.a.ip_be, a); ipstr(k.b.ip_be, b);
        double p[RF_NC], pm = 0;
        for (int c = 0; c < RF_NC; c++) { p[c] = r.sum[c] / (double)(1u << 30) / 10.0; if (p[c] > pm) pm = p[c]; }
        printf("%s,%u,%s,%u,%u,%u,%s,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%llu,%llu,%llu,%.1f,%.2f,%u",
               a, k.a.port, b, k.b.port, k.proto, r.cls, r.cls < RF_NC ? CLS[r.cls] : "?", pm, p[0], p[1], p[2], p[3], p[4],
               (unsigned long long)r.t_first, (unsigned long long)r.t_last, (unsigned long long)r.t_done,
               (r.t_last - r.t_first) / 1000.0, (r.t_done - r.t_last) / 1000.0, r.status);
        if (feats) {
            for (int i = 0; i < RF_NF; i++) {
                int q = (i == 6 || i == 7 || i == 14 || i == 15 || i == 17) ? 24 : 16;
                double v = (double)r.V[i] / (double)(1LL << q);
                if ((i >= 8 && i <= 13) || i == 18) v /= 1e6;      /* micro giay -> giay (don vi cua model) */
                printf(",%.9g", v);
            }
        }
        printf("\n");
    }
    if (count_only) printf("%d\n", n);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 4 && !strcmp(argv[1], "load")) return cmd_load(argv[2], argv[3]);
    if (argc >= 3 && !strcmp(argv[1], "dump")) return cmd_dump(argv[2], argc >= 4 && !strcmp(argv[3], "--features"), 0);
    if (argc >= 3 && !strcmp(argv[1], "count")) return cmd_dump(argv[2], 0, 1);
    fprintf(stderr, "Dung:\n  rf_tool load <maps_dir> <model.rfk>\n  rf_tool dump <maps_dir> [--features]\n  rf_tool count <maps_dir>\n");
    return 2;
}
