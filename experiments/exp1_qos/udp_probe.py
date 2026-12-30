#!/usr/bin/env python3
"""Latency probe per queue (see probe_setup.sh).
  udp_probe.py server [LOG]                              echo server on ports 39991..39994, runs on the lab server (WAN side);
                                                         LOG: arrival time of every probe (one-way delay upstream)
  udp_probe.py client SECONDS OUT.csv [HZ] [SERVER] [SRC]  runs on pi42: one echo flow per class, HZ packets per second each
OUT.csv: t_send (epoch), class (10/20/30/40), seq, rtt_ms (empty = no answer within 2 s)"""
import sys, socket, struct, time, threading, select
P0 = 39990; CLS = (10, 20, 30, 40)
if sys.argv[1] == "server":
    S = []; log = open(sys.argv[2], "a") if len(sys.argv) > 2 else None
    for i in range(4): s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("0.0.0.0", P0 + 1 + i)); S.append(s)
    while True:
        for s in select.select(S, [], [])[0]:
            d, a = s.recvfrom(2048); s.sendto(d, a)
            if log and len(d) >= 12: n, t = struct.unpack("!Id", d[:12]); log.write(f"{time.time():.4f},{CLS[S.index(s)]},{n},{t:.4f}\n"); log.flush()
secs, out = float(sys.argv[2]), sys.argv[3]; hz = float(sys.argv[4]) if len(sys.argv) > 4 else 5
srv = sys.argv[5] if len(sys.argv) > 5 else "192.168.101.218"; src = sys.argv[6] if len(sys.argv) > 6 else "192.168.1.50"
R = {}; lk = threading.Lock()
def rx(c, s):
    while True:
        try: d = s.recv(2048)
        except OSError: return
        n, t = struct.unpack("!Id", d[:12])
        with lk: R[c, n] = (time.time() - t) * 1e3
S = {}
for i, c in enumerate(CLS):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind((src, 0)); s.connect((srv, P0 + 1 + i)); S[c] = s; threading.Thread(target=rx, args=(c, s), daemon=True).start()
sent = []; t0 = time.time(); n = 0
while time.time() - t0 < secs:
    for c, s in S.items():
        t = time.time(); sent.append((t, c, n))
        try: s.send(struct.pack("!Id", n, t) + bytes(88))          # 128 bytes at L3
        except OSError: pass
    n += 1; d = t0 + n / hz - time.time()
    if d > 0: time.sleep(d)
time.sleep(2)
with open(out, "w") as f:
    f.write("t_send,class,seq,rtt_ms\n")
    for t, c, k in sent: f.write(f"{t:.4f},{c},{k},{'%.3f' % R[c, k] if (c, k) in R else ''}\n")
