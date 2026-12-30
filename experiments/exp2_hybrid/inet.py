#!/usr/bin/env python3
"""inet.py URLS.txt FLOWS_PER_S SECONDS OUT.csv [BYTES [K/P]] -- load generator of experiment 2 with real Internet flows (runs on pi42).
Opens FLOWS_PER_S new HTTPS connections per second, each to a public site of URLS.txt (lines "host path [address]", taken in turn;
with an address the connection goes to that address instead of the resolved one -- see run_inet.sh),
asks for the first BYTES (default 100000) of the file with a Range header ("{n}" in a path is replaced by BYTES, for sites
that take the size in the address), reads them and closes. The server sends no more than that: without the Range header a
site has sent 2-3 times BYTES before the close arrives, and 100 flows/s filled the lab's 40 Mbit/s line. So every flow is a real TCP+TLS flow from the pi
through the board to the Internet, long enough (more than 32 packets) for the board to label it.
The names are resolved once before the load starts, so the run itself opens no DNS flows.
K/P: this is process K of P that run side by side (one Python process manages about 100 TLS connections per second on a
Raspberry Pi 4, at full use of one core): FLOWS_PER_S is the rate of this process alone, its starts are shifted by K/P of
a step and it takes every P-th line of URLS.txt, so the P processes together give an even stream over all sites.
  inet.py check URLS.txt [BYTES]    one fetch per line, prints what came back (to weed out sites that answer too little)
OUT.csv: t_start (epoch, just before the SYN), sport, idx (line of URLS.txt), label (always Other: these are downloads),
         dst address, bytes read, seconds until BYTES were there, error."""
import sys, asyncio, ssl, time, socket, resource
chk = sys.argv[1] == "check"; U = [l.split() for l in open(sys.argv[2] if chk else sys.argv[1]) if l.strip() and l[0] != "#"]
rate, secs, outp = (1, len(U), None) if chk else (float(sys.argv[2]), float(sys.argv[3]), sys.argv[4]); LIM = int(sys.argv[3]) if chk and len(sys.argv) > 3 else int(sys.argv[5]) if not chk and len(sys.argv) > 5 else 100000; K, P = (int(x) for x in sys.argv[6].split("/")) if not chk and len(sys.argv) > 6 else (0, 1)
resource.setrlimit(resource.RLIMIT_NOFILE, (min(65536, resource.getrlimit(resource.RLIMIT_NOFILE)[1]),) * 2); ctx = ssl.create_default_context(); A = {}
for h, _, *a in U:
    if a: A[h] = a[:1]
    elif h not in A: A[h] = sorted({a[4][0] for a in socket.getaddrinfo(h, 443, socket.AF_INET, socket.SOCK_STREAM)})
rows = []
async def one(n, due, w0, t0):
    i = (n * P + K) % len(U); h, p = U[i][:2]; ip = A[h][(n // len(U)) % len(A[h])]; got = 0; sport = 0; err = ""; w = None; ts = time.monotonic()
    try:
        r, w = await asyncio.wait_for(asyncio.open_connection(ip, 443, ssl=ctx, server_hostname=h), 10); sport = w.get_extra_info("sockname")[1]
        w.write(f"GET {p.replace('{n}', str(LIM))} HTTP/1.1\r\nHost: {h}\r\nUser-Agent: curl/8.5.0\r\nAccept: */*\r\nRange: bytes=0-{LIM - 1}\r\nConnection: close\r\n\r\n".encode())
        while got < LIM:
            d = await asyncio.wait_for(r.read(65536), 10)
            if not d: break
            if not got: err = d[:12].decode("latin1").split(" ")[1] if d[:5] == b"HTTP/" else "?"
            got += len(d)
        err = "" if err == "200" or err == "206" else "http" + err
    except Exception as e: err = type(e).__name__
    if w: w.transport.abort()
    rows.append((w0 + ts - t0, sport, i, "Other", ip, got, time.monotonic() - ts, err))
async def main():
    t0 = time.monotonic() + K / P / rate; w0 = time.time() + K / P / rate; n = 0; T = []; late = 0
    while n < rate * secs:
        d = t0 + n / rate - time.monotonic()
        if d > 0: await asyncio.sleep(d)
        late = max(late, -d); T.append(asyncio.ensure_future(one(n, 0, w0, t0))); n += 1
    await asyncio.gather(*T); return n, late
n, late = asyncio.run(main()); rows.sort()
if chk:
    for r in rows: print(f"{U[r[2]][0]:34s} {r[4]:16s} bytes {r[5]:7d} in {r[6]:5.2f} s {r[7]}")
    sys.exit()
with open(outp, "w") as f:
    f.write("t_start,sport,idx,label,dst,bytes,secs,err\n")
    for r in rows: f.write(f"{r[0]:.4f},{r[1]},{r[2]},{r[3]},{r[4]},{r[5]},{r[6]:.3f},{r[7]}\n")
    ok = sum(1 for r in rows if not r[7] and r[5] >= LIM); f.write(f"# flows {n} complete {ok} worst lateness of a start {late * 1e3:.1f} ms\n")
