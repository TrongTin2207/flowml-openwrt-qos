import struct, numpy as np, sys
def load(fn):
    b = open(fn, "rb").read(); _, nf, nt, nn = struct.unpack("<4siii", b[:16]); B = np.frombuffer(b, "<f4", 10, 16).reshape(2, 5); r = np.frombuffer(b, "<i4", nt, 56); n = np.frombuffer(b, [("f", "<i4"), ("v", "<f4"), ("l", "<i4"), ("r", "<i4")], nn, 56 + 4 * nt); return B, r, n
def prob(M, X):
    B, r, n = M; S = np.zeros((len(X), 5))
    for t, o in enumerate(r):
        p = np.full(len(X), o)
        while True:
            nd = n[p]; go = nd["f"] >= 0
            if not go.any(): break
            p = np.where(go, np.where(X[np.arange(len(X)), np.maximum(nd["f"], 0)] < nd["v"], nd["l"], nd["r"]), p)
        S[:, t % 5] += n[p]["v"]
    e = np.exp(S - S.max(1, keepdims=True)); return e / e.sum(1, keepdims=True)
if __name__ == "__main__":
    R = [l.rstrip("\n").split(",") for l in open("data/live/rows3.csv")]; R = [r for r in R if len(r) == 222]; g = lambda s, p: np.array([[float(v) for v in r[1:]] for r in R if s in r[0] and p in r[0]], "f4")
    U, P = g("192.168.1.125|1254|", "91.189.91.107"), g("192.168.1.50|49242|", ""); M = load("off5d.fcm"); tu, tp = U[:, 0], P[:, 0]; U, P = U[:, 1:], P[:, 1:]
    print("pc rows", len(U), "pi rows", len(P)); pr = prob(M, U); print("pc P(VStream)", pr[:, 3].round(2)); print("pi P(VStream)", prob(M, P)[:, 3].round(2))
    names = ["age"] * 2 + ["proto/port"] * 4 + ["totals"] * 4 + ["up bytes/pkt", "down bytes/pkt", "up share bytes", "up share pkts", "rate"]
    for w in "all 5 15".split(): names += [f"{c} w{w}" for c in ("upPkt", "upByte", "dnPkt", "dnByte") for _ in range(9)] + [f"ratios w{w}"] * 3
    names += ["bursts"] * 12 + ["requests"] * 6 + ["other flows"] * 10 + ["shape"] * 27 + ["first32 objs"] * 17 + ["first32 pkts"] * 16; names = np.array(names)
    ks = [i for i, t in enumerate(tu) if t > 5]; mt = [int(np.abs(np.log(tp + 1) - np.log(tu[i] + 1)).argmin()) for i in ks]; out = []
    for nm in dict.fromkeys(names): X = U[ks].copy(); X[:, names == nm] = P[mt][:, names == nm]; out.append((prob(M, X)[:, 3].mean() - pr[ks, 3].mean(), nm))
    print("change of P(VStream) when the PC flow takes the pi's values:"); [print(f"  {d:+.3f} {n}") for d, n in sorted(out)[:14]]
    i, j = ks[len(ks) // 2], mt[len(ks) // 2]; print("age", tu[i], tp[j]); [print(k, names[k], round(float(U[i, k]), 3), round(float(P[j, k]), 3)) for k in list(range(6, 15)) + list(range(51, 54)) + list(range(144, 150)) + list(range(160, 220))]
