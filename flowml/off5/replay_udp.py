#!/usr/bin/env python3
"""replay recorded UDP flows through the router with the original sizes, directions and times.
server: replay_udp.py s PORT0 FILE   client: replay_udp.py c PORT0 FILE SERVER_IP SECS   FILE: json [{"name","pk":[[t,iplen,up],...]}], flow i uses PORT0+i"""
import sys, json, socket, time, threading
mode, p0, fl = sys.argv[1], int(sys.argv[2]), json.load(open(sys.argv[3])); pad = bytes(1500)
def run(s, peer, pk, up):
    t0 = time.monotonic()
    for t, n, u in pk:
        if u != up: continue
        d = t - (time.monotonic() - t0)
        if d > 0: time.sleep(d)
        try: s.sendto(pad[:max(n - 28, 1)], peer)
        except OSError: pass
def drain(s):
    while True:
        try: s.recv(2048)
        except OSError: return
def srv(i, f):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("0.0.0.0", p0 + i)); _, peer = s.recvfrom(2048); threading.Thread(target=drain, args=(s,), daemon=True).start(); run(s, peer, f["pk"], 0)
def cli(i, f):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind((sys.argv[6], 0)); pk = [p for p in f["pk"] if p[0] < float(sys.argv[5])]; print(f["name"], s.getsockname()[1], p0 + i, f"{time.time():.1f}", flush=True); threading.Thread(target=drain, args=(s,), daemon=True).start(); run(s, (sys.argv[4], p0 + i), pk, 1)
T = [threading.Thread(target=srv if mode == "s" else cli, args=(i, f)) for i, f in enumerate(fl)]; [t.start() for t in T]; [t.join() for t in T]
