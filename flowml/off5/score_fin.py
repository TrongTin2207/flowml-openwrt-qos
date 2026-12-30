import json, glob, re, collections
D = collections.defaultdict(list)
import sys
for i in (12,):
    for l in open(f"data/live/off_{i}.log", errors="ignore"):
        m = re.match(r"([\d.]+) D (\d+) (\w+) 192\.168\.1\.50:(\d+) ([\d.]+):(\d+) age ([\d.]+) (\w+) ([\d.]+) was \S+ bytes (\d+)", l)
        if m: t, fid, p, lp, ip, rp, age, c, pr, b = m.groups(); D[(p.upper(), ip, rp, lp)].append((float(t), float(age), c, int(b)))
cm = collections.Counter(); err = []; miss = 0; fr = []
for f in glob.glob("data/fin/outfin/*.json"):
    if f.endswith(".tmp"): continue
    j = json.load(open(f))
    for k, c in j["conns"].items():
        p, r, lp = k.split("|"); ip, rp = r.rsplit(":", 1); md, au, ot = c["media"], c["audio"], c["other"]; s = md + au + ot
        if s < 1e5: continue
        y = "VStream" if md >= 65536 and md >= .5 * s else None if (md >= 65536 and md >= .1 * s) or (au >= 65536 and au >= .5 * s) else "Other"
        if y is None: continue
        d = [x for x in D.get((p, ip, rp, lp), []) if j["t0"] - 3 <= x[0] - x[1] <= j["t1"] + 3]
        if not d: miss += 1; continue
        cm[(y, d[-1][2])] += 1; print("  ", y, "->", [x[2] for x in d], c["hosts"][:1], round(s / 1e6, 1)) if s > 3e6 else None
        ok = [x[1] for x in d if x[2] == y]; fr.append((y, ok[0] if ok else None))
        if d[-1][2] != y: err.append((j["id"], y, d[-1][2], c["hosts"][:1], round(s / 1e6, 2)))
print("sessions", len(glob.glob("data/fin/outfin/*.json")), dict(cm), "no decision logged", miss); print(err)
for y in ("VStream", "Other"): v = sorted(a for q, a in fr if q == y and a is not None); print(y, "first right answer median", v[len(v) // 2] if v else None)
