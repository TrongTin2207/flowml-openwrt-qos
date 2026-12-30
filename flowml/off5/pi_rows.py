"""rows written by the daemon (-r) + truth of the pi's own sessions (NetLog of the browser, curl) -> data/pi_rows.npz"""
import glob, re, json, numpy as np, pandas as pd, sys, collections
tr = collections.defaultdict(list)
for d in sys.argv[2:]:
    for f in glob.glob(d + "/*.json"):
        j = json.load(open(f))
        for k, c in j["conns"].items():
            p, r, lp = k.split("|"); md, au, ot = c["media"], c["audio"], c["other"]; s = md + au + ot
            if s < 5e4: continue
            y = 3 if md >= 65536 and md >= .5 * s else -1 if (md >= 65536 and md >= .1 * s) or (au >= 65536 and au >= .5 * s) else 0
            if y >= 0: tr[(p, r, lp)].append((j["t0"], j["t1"], y, j["id"], (c["hosts"] or ["?"])[0], s))
for f in glob.glob("data/long*.log"):
    for l in open(f):
        z = l.split()
        if len(z) == 7 and z[6 - 1] == "200" and float(z[5 - 1]) > 1e6: tr[("TCP", f"{z[3]}:{z[4]}" if False else "", "")] = []
X, y, g, h, i, T = [], [], [], [], [], []
DL = {}
for f in glob.glob("data/pilogs/long_dl*.log"):
    for l in open(f):
        z = l.split()
        if len(z) == 8 and z[6] == "200" and float(z[5]) > 1e6: DL[("TCP", f"{z[3]}:{z[4]}", z[2])] = (z[7].split("/")[2], z[7])
for l in open(sys.argv[1]):
    r = l.rstrip("\n").split(",")
    if len(r) != 222: continue
    p, c, cp, rip, rp, fid = r[0].split("|"); k = (p, f"{rip}:{rp}", cp)
    if c != "192.168.1.50": continue
    if k in DL: a = (0, DL[k][0], "dl_" + cp)
    elif tr.get(k): t = tr[k][-1]; a = (t[2], t[4], t[3])
    else: continue
    X.append([float(v) for v in r[2:]]); T.append(float(r[1])); y.append(a[0]); h.append(a[1]); g.append(a[2]); i.append(r[0])
X = np.array(X, "f4"); X[:, [2, 3, 4, 5, 152, 157, 158, 159]] = 0; y = np.array(y); i = np.array(i, object); c = pd.Series(i); n = c.groupby(c).transform("size").to_numpy(); tot = np.expm1(X[:, 7]) + np.expm1(X[:, 9])
np.savez("data/pi_rows.npz", X=X, y=y, id=i, T=np.array(T), host=np.array(h, object), ses=np.array(g, object), tot=tot, w=np.where(tot >= 1e5, 1., .3) / np.sqrt(n))
b = pd.DataFrame(dict(id=i, y=y, tot=tot, ses=g)).groupby("id").agg(y=("y", "last"), MB=("tot", lambda v: v.max() / 1e6)); print(b.groupby("y").agg(flows=("MB", "size"), big=("MB", lambda v: int((v > 1).sum())), MB=("MB", "sum")))
