import sys, struct, numpy as np, pandas as pd
CL = ["Other", "Game", "RTVideo", "VStream", "Voice"]
def load(fn):
    b = open(fn, "rb").read(); _, nf, nt, nn = struct.unpack_from("<4siii", b); B = np.frombuffer(b, "<f4", 10, 16).reshape(2, 5); r = np.frombuffer(b, "<i4", nt, 56); nd = np.frombuffer(b, [("f", "<i4"), ("v", "<f4"), ("l", "<i4"), ("r", "<i4")], nn, 56 + 4 * nt); return B, r, nd
def pred(m, X, T):
    B, r, nd = m; s = np.zeros((len(X), 5))
    for t, o in enumerate(r):
        c = np.full(len(X), o)
        while True:
            k = nd["f"][c] >= 0
            if not k.any(): break
            i = np.flatnonzero(k); n = nd[c[i]]; c[i] = np.where(X[i, n["f"]] < n["v"], n["l"], n["r"])
        s[:, t % 5] += nd["v"][c]
    return s, B[(T >= 1.5).astype(int)]
rows = [l.rstrip("\n").split(",") for l in open(sys.argv[1])]; rows = [r for r in rows if len(r) == 222]; k = np.array([r[0] for r in rows]); T = np.array([float(r[1]) for r in rows]); X = np.array([[float(v) for v in r[2:]] for r in rows], "f4"); print("rows", len(k), "flows", len(set(k)))
for fn in sys.argv[2:]:
    s, b = pred(load(fn), X, T)
    for nm, z in (("with bias", s + b), ("no bias", s)):
        q = z.argmax(1); print("==", fn, nm); d = pd.DataFrame(dict(k=k, q=[CL[i] for i in q])); g = d.groupby("k").q.value_counts().unstack(fill_value=0); last = d.groupby("k").q.last(); print("last label:", last.value_counts().to_dict())
        for p in ("192.168.1.207|61533", "192.168.1.207|61564", "192.168.1.125|41641|192.168.101.218"): print("  ", p, g[g.index.str.contains(p, regex=False)].sum().to_dict())
        e = last[~last.isin(["Other", "VStream"])]; print("   others not Other/VStream:", {a: v for a, v in e.items()})
