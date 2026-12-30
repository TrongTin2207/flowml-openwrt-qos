#!/usr/bin/env python3
"""replay.py -- load generator of experiment 2: new flows at a fixed rate, each one a recorded flow (flows.json) replayed
as UDP with the recorded packet sizes, directions and times. The models only look at size, direction and time, so the
board sees the same thing whatever the original protocol was.
  replay.py server PORT FLOWS.json                                   on the lab server (WAN side): answers every flow
  replay.py client SERVER PORT FLOWS.json FLOWS_PER_S SECONDS OUT.csv [SRC_IP]   on pi42
The first packet of a flow carries the index of the recording, so the server knows which packets to send back and when
(counted from the arrival of that first packet). Every flow uses its own source port, 20000 upward.
OUT.csv: t_start (epoch), sport, flow index, label -- the truth for the analysis."""
import sys, json, socket, struct, time, heapq, select, random
mode = sys.argv[1]; pad = bytes(1500)
if mode == "server":
    port, F = int(sys.argv[2]), json.load(open(sys.argv[3])); DN = [[(t, n) for t, n, u in f["pk"] if not u] for f in F]
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 8 << 20); s.bind(("0.0.0.0", port)); s.setblocking(False); H = []; seen = {}; k = 0
    while True:
        now = time.monotonic()
        while H and H[0][0] <= now:
            _, _, a, n = heapq.heappop(H)
            try: s.sendto(pad[:n - 28], a)
            except OSError: pass
        if select.select([s], [], [], max(0, min(H[0][0] - time.monotonic(), .2)) if H else .2)[0]:
            for _ in range(256):
                try: d, a = s.recvfrom(2048)
                except OSError: break
                if a not in seen and d[:2] == b"HM":
                    i = struct.unpack("!H", d[2:4])[0]; t0 = time.monotonic(); seen[a] = t0
                    for t, n in DN[i % len(DN)]: k += 1; heapq.heappush(H, (t0 + t, k, a, n))
        if len(seen) > 50000: seen = {a: t for a, t in seen.items() if time.monotonic() - t < 30}
srv, port, F, rate, secs, out = sys.argv[2], int(sys.argv[3]), json.load(open(sys.argv[4])), float(sys.argv[5]), float(sys.argv[6]), open(sys.argv[7], "w"); src = sys.argv[8] if len(sys.argv) > 8 else "192.168.1.50"
import resource; resource.setrlimit(resource.RLIMIT_NOFILE, (min(65536, resource.getrlimit(resource.RLIMIT_NOFILE)[1]),) * 2)
UP = [[(t, n) for t, n, u in f["pk"] if u] for f in F]; rnd = random.Random(1); order = list(range(len(F))); rnd.shuffle(order)
H = []; k = 0; nf = 0; t0 = time.monotonic(); w0 = time.time(); out.write("t_start,sport,idx,label\n"); late = 0
while True:
    now = time.monotonic()
    while nf < rate * secs and t0 + nf / rate <= now:                    # open the flows that are due
        i = order[nf % len(order)]; s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
        try: s.bind((src, 20000 + nf)); s.connect((srv, port))
        except OSError: s.close(); nf += 1; continue
        st = t0 + nf / rate; out.write(f"{w0 + st - t0:.4f},{20000 + nf},{i},{F[i]['label']}\n")
        for j, (t, n) in enumerate(UP[i]): k += 1; heapq.heappush(H, (st + t, k, s, n, j, j == len(UP[i]) - 1, i))
        nf += 1
    while H and H[0][0] <= now:
        tt, _, s, n, j, last, i = heapq.heappop(H); late = max(late, now - tt)
        try: s.send((b"HM" + struct.pack("!H", i) + pad[:n - 32]) if j == 0 else pad[:n - 28])
        except OSError: pass
        if last: s.close()
    if nf >= rate * secs and not H: break
    nx = min(H[0][0] if H else 1e18, t0 + nf / rate if nf < rate * secs else 1e18); d = nx - time.monotonic()
    if d > 0: time.sleep(min(d, .05))
out.write(f"# flows {nf} worst lateness of a packet {late * 1e3:.1f} ms\n"); out.close()
