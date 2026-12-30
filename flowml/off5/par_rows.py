"""rows the daemon wrote (-R) while the pi ran par_dl.py + the pi's log of its own connections -> data/par_rows.npz (all Other: downloads)"""
import sys, glob, numpy as np, pandas as pd
DL = {}
for f in sys.argv[2:]:
    for l in open(f):
        z = l.split()
        if len(z) == 10 and z[6] == "200" and float(z[5]) > 3e5: DL[(f"{z[3]}:{z[4]}", z[2])] = (z[8].split("_")[1], z[8], float(z[0]), float(z[1]), int(z[9]))
X, T, i, h, g = [], [], [], [], []
for l in open(sys.argv[1]):
    r = l.rstrip("\n").split(",")
    if len(r) != 222: continue
    p, c, cp, rip, rp, fid = r[0].split("|"); k = (f"{rip}:{rp}", cp)
    if c != "192.168.1.50" or p != "TCP" or k not in DL: continue
    X.append([float(v) for v in r[2:]]); T.append(float(r[1])); i.append(r[0]); h.append(DL[k][0]); g.append(DL[k][1])
X = np.array(X, "f4"); X[:, [2, 3, 4, 5, 152, 157, 158, 159]] = 0; i = np.array(i, object); c = pd.Series(i); n = c.groupby(c).transform("size").to_numpy(); tot = np.expm1(X[:, 7]) + np.expm1(X[:, 9])
np.savez("data/par_rows.npz", X=X, y=np.zeros(len(X), int), id=i, T=np.array(T), host=np.array(h, object), ses=np.array(g, object), tot=tot, w=1 / np.sqrt(n))
b = pd.DataFrame(dict(id=i, host=h, ses=g, tot=tot)).groupby("id").agg(host=("host", "first"), ses=("ses", "first"), MB=("tot", lambda v: v.max() / 1e6)); print("rows", len(X), "flows", len(b), "of", len(DL), "logged connections"); print(b.groupby("host").agg(flows=("MB", "size"), ses=("ses", "nunique"), MB=("MB", "sum")).round(0))
