"""flows first seen mid-flow (after a daemon restart): what the model says in their first seconds, with the early / late / no class offsets"""
import numpy as np, pandas as pd; from swapdiag import load, prob
M = load("off5k.fcm"); R = [l.rstrip("\n").split(",") for l in open("data/live/rows_par.csv")]; R = [r for r in R if len(r) == 222]
X = np.array([[float(v) for v in r[2:]] for r in R], "f4"); X[:, [2, 3, 4, 5, 152, 157, 158, 159]] = 0; T = np.array([float(r[1]) for r in R]); I = np.array([r[0] for r in R]); CL = ["Other", "Game", "RTVideo", "VStream", "Voice"]
mid = X[:, 187] == -1; print("rows", len(X), "mid rows", int(mid.sum()), "mid flows", len(set(I[mid])))
for lo, hi in ((0, 1.5), (1.5, 20), (20, 1e9)):
    k = mid & (T >= lo) & (T < hi)
    if not k.any(): continue
    P = np.log(prob(M, X[k]) + 1e-9); tot = np.expm1(X[k, 7]) + np.expm1(X[k, 9])
    for nm, B in (("early offsets", M[0][0]), ("late offsets", M[0][1]), ("none", np.zeros(5))): print(f"age {lo}-{hi} rows {int(k.sum())} median bytes {int(np.median(tot))} | {nm}:", pd.Series([CL[c] for c in (P + B).argmax(1)]).value_counts().to_dict())
