/* gen.c -- the load generator of inet.py in C: same arguments, same CSV, a fraction of the CPU.
 *   gen URLS.txt FLOWS_PER_S SECONDS OUT.csv [BYTES [K/P]]
 * Each flow: a new TCP + TLS connection to a public site (one line "host path" of URLS.txt, names resolved once at the
 * start), GET with "Range: bytes=0-(BYTES-1)", read BYTES, close. inet.py at 100 flows/s took a whole core of the pi and
 * left too little for the browsers of the application scenarios (app.sh); that is why this exists.
 * Difference from inet.py: the server certificate is not checked (no CA lookup, less CPU).
 * The pi has OpenSSL's libraries but not its headers, so the few functions used are declared here by hand.
 *   gcc -O2 gen.c -o gen -l:libssl.so.3 -l:libcrypto.so.3 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <netdb.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/resource.h>
#include <netinet/in.h>
#include <arpa/inet.h>
typedef struct ssl_st SSL; typedef struct ssl_ctx_st SSL_CTX; typedef struct ssl_method_st SSL_METHOD;
const SSL_METHOD *TLS_client_method(void); SSL_CTX *SSL_CTX_new(const SSL_METHOD *); SSL *SSL_new(SSL_CTX *);
int SSL_set_fd(SSL *, int); long SSL_ctrl(SSL *, int, long, void *); int SSL_connect(SSL *); int SSL_get_error(const SSL *, int);
int SSL_write(SSL *, const void *, int); int SSL_read(SSL *, void *, int); void SSL_free(SSL *);
enum { WANT_READ = 2, WANT_WRITE = 3 };
enum { CONNECTING, HANDSHAKE, SENDING, READING };
typedef struct Flow { int fd, st, idx, sport; SSL *ssl; double t0, last; long got; struct Flow *prev, *next; } Flow;
typedef struct { char host[128], path[256]; struct in_addr ip; } Url;
static Url U[256]; static int NU, ep, nflows, ncomplete; static SSL_CTX *ctx; static FILE *out; static long LIM = 100000;
static Flow head = {.prev = &head, .next = &head};
static double now(void) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void done(Flow *f, const char *err) {
    fprintf(out, "%.6f,%d,%d,Other,%s,%ld,%.4f,%s\n", f->t0, f->sport, f->idx, inet_ntoa(U[f->idx].ip), f->got, now() - f->t0, err);
    if (!*err && f->got >= LIM) ncomplete++;
    if (f->ssl) SSL_free(f->ssl);
    struct linger l = {1, 0}; setsockopt(f->fd, SOL_SOCKET, SO_LINGER, &l, sizeof l); close(f->fd);   /* abort, as inet.py does */
    f->prev->next = f->next; f->next->prev = f->prev; free(f);
}
static void want(Flow *f, int ev) { struct epoll_event e = {.events = ev, .data.ptr = f}; epoll_ctl(ep, EPOLL_CTL_MOD, f->fd, &e); }
static int again(Flow *f, int r) {          /* 1: wait for the socket; 0: a real error */
    int e = SSL_get_error(f->ssl, r);
    if (e == WANT_READ) { want(f, EPOLLIN); return 1; }
    if (e == WANT_WRITE) { want(f, EPOLLOUT); return 1; }
    return 0;
}
static void step(Flow *f) {
    char buf[65536]; int r;
    f->last = now();
    if (f->st == CONNECTING) {
        int err = 0; socklen_t l = sizeof err; getsockopt(f->fd, SOL_SOCKET, SO_ERROR, &err, &l);
        if (err) { done(f, err == ECONNREFUSED ? "ConnectionRefusedError" : "OSError"); return; }
        struct sockaddr_in a; l = sizeof a; getsockname(f->fd, (struct sockaddr *)&a, &l); f->sport = ntohs(a.sin_port);
        f->ssl = SSL_new(ctx); SSL_set_fd(f->ssl, f->fd); SSL_ctrl(f->ssl, 55, 0, U[f->idx].host);   /* 55: server name */
        f->st = HANDSHAKE;
    }
    if (f->st == HANDSHAKE) {
        r = SSL_connect(f->ssl);
        if (r != 1) { if (!again(f, r)) done(f, "SSLError"); return; }
        f->st = SENDING;
    }
    if (f->st == SENDING) {
        char path[300], *p = strstr(U[f->idx].path, "{n}");
        if (p) snprintf(path, sizeof path, "%.*s%ld%s", (int)(p - U[f->idx].path), U[f->idx].path, LIM, p + 3); else strcpy(path, U[f->idx].path);
        int n = snprintf(buf, sizeof buf, "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: curl/8.5.0\r\nAccept: */*\r\nRange: bytes=0-%ld\r\nConnection: close\r\n\r\n", path, U[f->idx].host, LIM - 1);
        r = SSL_write(f->ssl, buf, n);
        if (r <= 0) { if (!again(f, r)) done(f, "ConnectionResetError"); return; }
        f->st = READING; want(f, EPOLLIN);
    }
    while (f->st == READING) {
        r = SSL_read(f->ssl, buf, sizeof buf);
        if (r <= 0) { if (!again(f, r)) done(f, f->got < 200 ? "ConnectionResetError" : "short"); return; }
        if (f->got == 0 && r > 12 && buf[9] != '2') { f->got += r; done(f, "http"); return; }
        f->got += r;
        if (f->got >= LIM) { done(f, ""); return; }
    }
}
int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "gen URLS.txt FLOWS_PER_S SECONDS OUT.csv [BYTES [K/P]]\n"); return 2; }
    double rate = atof(argv[2]), secs = atof(argv[3]); int K = 0, P = 1; char line[512];
    if (argc > 5) LIM = atol(argv[5]);
    if (argc > 6) sscanf(argv[6], "%d/%d", &K, &P);
    FILE *uf = fopen(argv[1], "r"); if (!uf) { perror(argv[1]); return 1; }
    while (fgets(line, sizeof line, uf) && NU < 256) {
        if (line[0] == '#' || sscanf(line, "%127s %255s", U[NU].host, U[NU].path) != 2) continue;
        struct addrinfo h = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM}, *ai;
        if (getaddrinfo(U[NU].host, "443", &h, &ai)) { fprintf(stderr, "cannot resolve %s\n", U[NU].host); return 1; }
        U[NU].ip = ((struct sockaddr_in *)ai->ai_addr)->sin_addr; freeaddrinfo(ai); NU++;
    }
    struct rlimit rl; getrlimit(RLIMIT_NOFILE, &rl); rl.rlim_cur = rl.rlim_max < 65536 ? rl.rlim_max : 65536; setrlimit(RLIMIT_NOFILE, &rl);
    ctx = SSL_CTX_new(TLS_client_method()); out = fopen(argv[4], "w"); ep = epoll_create1(0);
    fprintf(out, "t_start,sport,idx,label,dst,bytes,secs,err\n");
    long total = (long)(rate * secs + 0.5), n = 0; double t0 = now() + (double)K / P / rate, late = 0;
    struct epoll_event ev[256];
    while (n < total || head.next != &head) {
        double t = now(), due = t0 + n / rate;
        while (n < total && t >= due) {
            Flow *f = calloc(1, sizeof *f); f->idx = (int)((n * P + K) % NU); f->t0 = f->last = t; if (t - due > late) late = t - due;
            f->fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
            struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(443), .sin_addr = U[f->idx].ip};
            f->next = &head; f->prev = head.prev; head.prev->next = f; head.prev = f; nflows++; n++;
            if (f->fd < 0) { f->fd = -1; done(f, "OSError"); }
            else if (connect(f->fd, (struct sockaddr *)&a, sizeof a) && errno != EINPROGRESS) done(f, "OSError");
            else { struct epoll_event e = {.events = EPOLLOUT, .data.ptr = f}; epoll_ctl(ep, EPOLL_CTL_ADD, f->fd, &e); }
            due = t0 + n / rate;
        }
        int wait = n < total ? (int)((due - now()) * 1000) : 200; if (wait < 0) wait = 0; if (wait > 200) wait = 200;
        int k = epoll_wait(ep, ev, 256, wait);
        for (int i = 0; i < k; i++) step(ev[i].data.ptr);
        t = now();                                   /* 10 s without progress: the same limit as inet.py */
        for (Flow *f = head.next, *nx; f != &head; f = nx) { nx = f->next; if (t - f->last > 10) done(f, "TimeoutError"); }
    }
    fprintf(out, "# flows %d complete %d worst lateness of a start %.1f ms\n", nflows, ncomplete, late * 1e3);
    fclose(out); return 0;
}
