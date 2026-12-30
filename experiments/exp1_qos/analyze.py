#!/usr/bin/env python3
"""analyze.py RUN_DIR... -- experiment 1: one column per run (results/exp1/NAME), written to stdout as a markdown table
and to RUN_DIR/summary.json. Everything is computed over the seconds in which the probes ran.
  per queue (1:10 .. 1:40): probe round-trip p50 / p95 (ms), probe loss (%), Mbit/s sent through the queue, packets dropped
  per label (what flowml called the flows): Mbit/s down and up, number of flows that carried more than 100 kB
  video (if vstream.csv): seconds to the first picture, seconds the picture stood still, share of time per resolution
  board: CPU busy %"""
import sys, json, re, csv, os, collections
def pct(x, p): x = sorted(x); return x[min(len(x) - 1, int(p * len(x)))] if x else None
def samp(path):
    S = []; cur = None; sec = None; start = None
    for l in open(path, errors="replace"):
        l = l.rstrip("\n")
        if l.startswith("#START"): _, e, u = l.split(); start = float(e) - float(u); continue
        if l.startswith("#T "): cur = dict(t=start + float(l[3:]), cpu=None, tc={}, fl=None); S.append(cur); sec = "cpu"; continue
        if cur is None: continue
        if l.startswith("#TC"): sec = "tc"; cls = None; continue
        if l.startswith("#ST"): sec = "st"; continue
        if l.startswith("#FL"): sec = "fl"; cur["fl"] = {}; continue
        if l.startswith("#P"): continue
        if sec == "cpu" and l.startswith("cpu "): cur["cpu"] = [int(x) for x in l.split()[1:8]]
        elif sec == "tc":
            m = re.match(r"class ppehtb (1:\d+)", l)
            if m: cls = m[1]
            m = re.match(r"\s*Sent (\d+) bytes (\d+) pkt \(dropped (\d+)", l)
            if m and cls: cur["tc"][cls] = (int(m[1]), int(m[2]), int(m[3]))
        elif sec == "fl":
            w = l.split()
            if len(w) > 10 and w[2] in ("tcp", "udp"):
                up = next((int(x[3:]) for x in w if x.startswith("up=")), 0); dn = next((int(x[3:]) for x in w if x.startswith("dn=")), 0)
                cur["fl"][w[0]] = (w[6] if w[6] != "-" else "none", w[3], w[4], up, dn)
    return S
def run(d):
    R = dict(name=os.path.basename(d.rstrip("/"))); meta = dict(x.split("=", 1) for x in open(f"{d}/meta.txt").read().split() if "=" in x); R["mode"] = meta["mode"]; R["load"] = f"{meta['bg']}+{meta['web']}"
    off = float(meta["clock_pi"]) - float(meta["clock_board"])                       # pi clock - board clock (the two were read ~0.5 s apart)
    P = list(csv.DictReader(open(f"{d}/probe.csv"))); t0, t1 = float(P[0]["t_send"]), float(P[-1]["t_send"]); R["seconds"] = round(t1 - t0, 1)
    for c in ("10", "20", "30", "40"):
        x = [r for r in P if r["class"] == c]; v = [float(r["rtt_ms"]) for r in x if r["rtt_ms"]]
        R[f"q{c}"] = dict(rtt_p50=pct(v, .5), rtt_p95=pct(v, .95), loss_pct=round(100 * (len(x) - len(v)) / max(len(x), 1), 1))
    S = [s for s in samp(f"{d}/board.samp") if t0 <= s["t"] + off <= t1 and s["tc"]]; a, b = S[0], S[-1]; dt = b["t"] - a["t"]
    for c in ("10", "20", "30", "40"):
        k = "1:" + c
        if k in a["tc"] and k in b["tc"]: R[f"q{c}"].update(mbit=round((b["tc"][k][0] - a["tc"][k][0]) * 8 / dt / 1e6, 2), dropped=b["tc"][k][2] - a["tc"][k][2])
    ca, cb = a["cpu"], b["cpu"]; tot = sum(cb) - sum(ca); R["cpu_busy_pct"] = round(100 * (tot - (cb[3] - ca[3]) - (cb[4] - ca[4])) / tot, 1)
    F = [s for s in S if s["fl"] is not None]; fa, fb = F[0], F[-1]; fdt = fb["t"] - fa["t"]; L = collections.defaultdict(lambda: [0, 0, 0]); top = []
    for fid, (lab, src, dst, up, dn) in fb["fl"].items():
        o = fa["fl"].get(fid); du, dd = up - (o[3] if o else 0), dn - (o[4] if o else 0)
        if "3999" in dst.rsplit(":", 1)[-1][:4] and dst.startswith("192.168.101.218"): continue          # the probes
        L[lab][0] += dd; L[lab][1] += du; L[lab][2] += du + dd > 1e5; top.append((du + dd, lab, src, dst))
    R["labels"] = {k: dict(down_mbit=round(v[0] * 8 / fdt / 1e6, 2), up_mbit=round(v[1] * 8 / fdt / 1e6, 2), flows=v[2]) for k, v in sorted(L.items())}
    R["top_flows"] = [dict(mbit=round(x[0] * 8 / fdt / 1e6, 2), label=x[1], src=x[2], dst=x[3]) for x in sorted(top, reverse=True)[:8]]
    if os.path.exists(f"{d}/vstream.csv"):
        G = []                                                                       # one list of samples per page load
        for l in open(f"{d}/vstream.csv"):
            if l.startswith("# navigate"): G.append([float(l.split()[2])])
            elif l[0].isdigit() and G:
                w = l.strip().split(",")
                if w[1]: G[-1].append((float(w[0]), float(w[1]), float(w[2]), int(w[4]), int(w[6])))
        starts = []; stall = watched = 0; res = collections.Counter(); buf = []; nostart = 0
        for g in G:
            nav, V = g[0], g[1:]; st = next((t for t, ct, *_ in V if ct > .1), None)
            if st is None: nostart += 1; continue
            starts.append(st - nav); W = [x for x in V if x[0] >= st]; buf += [x[2] for x in W]
            for p, q in zip(W, W[1:]):
                w = q[0] - p[0]; watched += w; res[q[3]] += w
                if q[1] - p[1] < .5 * w: stall += w                                   # the position moved less than half of the wall time
        R["video"] = dict(loads=len(G), never_started=nostart, start_p50_s=pct(starts, .5), start_max_s=max(starts) if starts else None, stall_s=round(stall, 1), watched_s=round(watched, 1),
                          buffer_p50_s=pct(buf, .5), resolution={f"{h}p": round(100 * s / max(sum(res.values()), 1e-9)) for h, s in sorted(res.items())})
    json.dump(R, open(f"{d}/summary.json", "w"), indent=1); return R
RS = [run(d) for d in sys.argv[1:]]; f = lambda x, n=1: "-" if x is None else f"{x:.{n}f}"
rows = [("mode", lambda r: r["mode"]), ("load (downloads+web)", lambda r: r["load"]), ("seconds measured", lambda r: f(r["seconds"], 0))]
for c, nm in (("10", "1:10 Voice/Game"), ("20", "1:20 RTVideo"), ("30", "1:30 VStream"), ("40", "1:40 Other")):
    rows += [(f"{nm}: probe RTT p50 / p95 ms", lambda r, c=c: f"{f(r['q' + c]['rtt_p50'])} / {f(r['q' + c]['rtt_p95'])}"), (f"{nm}: probe loss %", lambda r, c=c: f(r["q" + c]["loss_pct"])),
             (f"{nm}: Mbit/s, dropped", lambda r, c=c: f"{f(r['q' + c].get('mbit'), 2)}, {r['q' + c].get('dropped', '-')}")]
for lab in sorted({k for r in RS for k in r["labels"]}): rows.append((f"label {lab}: down / up Mbit/s (flows > 100 kB)", lambda r, lab=lab: "-" if lab not in r["labels"] else f"{r['labels'][lab]['down_mbit']} / {r['labels'][lab]['up_mbit']} ({r['labels'][lab]['flows']})"))
if any("video" in r for r in RS):
    g = lambda r, k: r.get("video", {}).get(k)
    rows += [("video: page loads (never started)", lambda r: f"{g(r, 'loads')} ({g(r, 'never_started')})"), ("video: first picture after s, median / worst", lambda r: f"{f(g(r, 'start_p50_s'))} / {f(g(r, 'start_max_s'))}"), ("video: picture stood still s / watched s", lambda r: f"{f(g(r, 'stall_s'))} / {f(g(r, 'watched_s'))}"),
             ("video: buffer ahead p50 s", lambda r: f(g(r, "buffer_p50_s"))), ("video: resolution (% of time)", lambda r: " ".join(f"{k} {v}%" for k, v in (g(r, "resolution") or {}).items()) or "-")]
rows.append(("board CPU busy %", lambda r: f(r["cpu_busy_pct"])))
print("| | " + " | ".join(r["name"] for r in RS) + " |"); print("|---|" + "---|" * len(RS))
for nm, fn in rows: print(f"| {nm} | " + " | ".join(str(fn(r)) for r in RS) + " |")
