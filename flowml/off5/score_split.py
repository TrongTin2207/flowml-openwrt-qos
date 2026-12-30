import json, glob, re, collections, sys
D = collections.defaultdict(list)
for l in open(sys.argv[1], errors="ignore"):
    m = re.match(r"([\d.]+) ([DK]) (\d+) (\w+) 192\.168\.1\.50:(\d+) ([\d.]+):(\d+) age ([\d.]+) (\w+) ([\d.]+) was \S+ bytes (\d+)", l)
    if m: t, w, fid, p, lp, ip, rp, age, c, pr, b = m.groups(); D[(p.upper(), ip, rp, lp)].append((float(t), float(age), c, w))
cm = collections.Counter(); first = collections.Counter(); who = collections.Counter(); ch = collections.Counter(); err = []
for f in glob.glob(sys.argv[2] + "/*.json"):
    j = json.load(open(f))
    for k, c in j["conns"].items():
        p, r, lp = k.split("|"); ip, rp = r.rsplit(":", 1); md, au, ot = c["media"], c["audio"], c["other"]; s = md + au + ot
        if s < 1e5: continue
        y = "VStream" if md >= 65536 and md >= .5 * s else None if (md >= 65536 and md >= .1 * s) or (au >= 65536 and au >= .5 * s) else "Other"
        d = [x for x in D.get((p, ip, rp, lp), []) if j["t0"] - 3 <= x[0] - x[1] <= j["t1"] + 3]
        if y is None or not d: continue
        cm[(y, d[-1][2] == y)] += 1; w = "kernel" if d[0][3] == "K" else "userspace"; who[w] += 1; first[(w, y, d[0][2] == y)] += 1
        if w == "kernel" and len(d) > 1: ch[("kernel label kept" if all(x[2] == d[0][2] for x in d) else "kernel label changed later", d[0][2] == y, d[-1][2] == y)] += 1
        if d[-1][2] != y: err.append((j["id"], y, [x[3] + ":" + x[2] for x in d], c["hosts"][:1], round(s / 1e6, 1)))
print("last label right:", {f"{y}": f"{cm[(y, True)]}/{cm[(y, True)] + cm[(y, False)]}" for y in ("Other", "VStream")}); print("first label by:", dict(who)); print("first label right:", {f"{w} {y}": f"{first[(w, y, True)]}/{first[(w, y, True)] + first[(w, y, False)]}" for w in ("kernel", "userspace") for y in ("Other", "VStream")}); print({f"{a}, first {'right' if b else 'wrong'}, last {'right' if c else 'wrong'}": n for (a, b, c), n in ch.items()}); print(err)
