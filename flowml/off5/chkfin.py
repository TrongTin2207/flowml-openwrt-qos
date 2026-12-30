"""unseen live sessions (data/fin) and the PC's Meet flow, scored with given models"""
import sys, numpy as np, pandas as pd; from swapdiag import load, prob
z = np.load("data/pi_fin.npz", allow_pickle=True); X, y, T, tot, i = (z[k] for k in ("X", "y", "T", "tot", "id")); la = np.zeros(len(y), bool); la[list({q: j for j, q in enumerate(i)}.values())] = True
R = [l.rstrip("\n").split(",") for l in open("data/live/rows5.csv")]; R = [r for r in R if len(r) == 222 and "74.125.250.243|3478" in r[0]]; M = np.array([[float(v) for v in r[1:]] for r in R], "f4"); CL = ["Other", "Game", "RTVideo", "VStream", "Voice"]
for fn in sys.argv[1:]:
    m = load(fn); f = lambda x, t: (np.log(prob(m, x) + 1e-9) + m[0][(t >= 1.5).astype(int)]).argmax(1); q = f(X, T); b = la & (tot >= 1e5); print(fn, {CL[c]: f"{int((q[b & (y == c)] == c).sum())}/{int((b & (y == c)).sum())}" for c in (0, 3)}, "every answer", {CL[c]: round(float(np.mean(q[(tot >= 1e5) & (y == c)] == c)), 3) for c in (0, 3)}, "| Meet", pd.Series([CL[c] for c in f(M[:, 1:], M[:, 0])]).value_counts().to_dict())
