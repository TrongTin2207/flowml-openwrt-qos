"""par_dl.py SCEN.json LOG: downloads the way a game/app updater does them, for the board to see.
Each scenario: N keep-alive HTTPS connections to one server at the same time, each asking for one piece after another
(Range requests), optionally slowed down. One log line per connection, same columns as long_dl.py."""
import json, sys, time, socket, ssl, threading, random, urllib.parse, urllib.request
def resolve(u):
    for _ in range(4):
        q = urllib.request.Request(u, method="HEAD", headers={"User-Agent": "Mozilla/5.0"})
        try:
            with urllib.request.urlopen(q, timeout=15) as r: return r.geturl(), int(r.headers.get("Content-Length") or 0)
        except Exception as e: err = e; time.sleep(1)
    raise err
def conn(u, ip, size, secs, mode, rate, out, sid, rnd):
    p = urllib.parse.urlsplit(u); path = p.path + ("?" + p.query if p.query else ""); tot = 0; nreq = 0; t0 = time.time(); lp = 0; code = 0
    try:
        s = socket.create_connection((ip, 443), timeout=15); s = ssl.create_default_context().wrap_socket(s, server_hostname=p.hostname); lp = s.getsockname()[1]; s.settimeout(20); buf = b""
        while time.time() - t0 < secs:
            if mode == "whole": a, n = 0, size
            else:
                n = int(mode) if str(mode).isdigit() else int(min(max(rnd.lognormvariate(13.2, 1.5), 2e4), 1.6e7)); n = min(n, size); a = rnd.randrange(0, max(size - n, 1))
            s.sendall((f"GET {path} HTTP/1.1\r\nHost: {p.hostname}\r\nUser-Agent: Mozilla/5.0\r\nAccept: */*\r\nRange: bytes={a}-{a + n - 1}\r\nConnection: keep-alive\r\n\r\n").encode()); nreq += 1
            while b"\r\n\r\n" not in buf:
                d = s.recv(65536)
                if not d: raise EOFError
                buf += d
            h, buf = buf.split(b"\r\n\r\n", 1); hl = h.decode("latin1").split("\r\n"); code = int(hl[0].split()[1]); cl = 0
            for l in hl[1:]:
                if l.lower().startswith("content-length:"): cl = int(l.split(":")[1])
            if code not in (200, 206): break
            got = len(buf); buf = b""
            while got < cl:
                if time.time() - t0 > secs: raise TimeoutError
                d = s.recv(min(262144, cl - got))
                if not d: raise EOFError
                got += len(d); tot += len(d)
                if rate:
                    w = (tot) / rate - (time.time() - t0)
                    if w > 0: time.sleep(min(w, 1))
            tot = tot if got >= cl else tot
            if mode == "whole": break
    except Exception as e: pass
    out.append(f"{t0:.1f} {time.time():.1f} {lp} {ip} 443 {tot} {200 if code in (200, 206) and tot else code} {u} {sid} {nreq}")
for sc in json.load(open(sys.argv[1])):
    rnd = random.Random(sc["id"]); out = []
    try:
        u, size = resolve(sc["url"]); ip = socket.gethostbyname(urllib.parse.urlsplit(u).hostname)
        if size < 1e6: raise ValueError("size %d" % size)
        th = [threading.Thread(target=conn, args=(u, ip, size, sc["secs"], sc["mode"], sc.get("rate"), out, sc["id"], random.Random(sc["id"] + str(i)))) for i in range(sc["n"])]
        for i, t in enumerate(th): t.start(); time.sleep(sc.get("stagger", .15))
        for t in th: t.join()
    except Exception as e: out.append(f"# {sc['id']} failed {e!r}")
    open(sys.argv[2], "a").write("\n".join(out) + "\n"); time.sleep(4)
