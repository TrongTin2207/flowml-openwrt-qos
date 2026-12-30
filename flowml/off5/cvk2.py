from kdata import *; from sklearn.ensemble import RandomForestClassifier, ExtraTreesClassifier
C.setup("drop"); T = ktable(); K = np.stack(T.K); yk = T.y.to_numpy(); Z = np.load(H / "data/cv12_drop.npz", allow_pickle=True); P = Z["P"]; B1 = np.array([[0, 0, .5, 0, .5], [0, 1.25, 0, 0, 0]])
fold = {}
for f, (a, b) in enumerate(GroupKFold(4).split(L["y"], groups=L["app"])):
    for q in set(L["app"][b]): fold[q] = f
tf = T.app.map(fold).fillna(-1).astype(int).to_numpy(); real = (T.kind == "real").to_numpy(); hold_ = np.isin(T.base, list(hold)); isg_ = np.array([C.isg[j] if j >= 0 else False for j in T.j]); usek = np.array([bool(C.use[j]) if j >= 0 else True for j in T.j])
def mk(kind, n=120, d=14, ml=2): return (RandomForestClassifier if kind == "rf" else ExtraTreesClassifier)(n_estimators=n, max_depth=d, min_samples_leaf=ml, max_features=.35, n_jobs=22, random_state=0)
for kind, n, d, ml in (("rf", 120, 14, 2), ("rf", 60, 14, 4), ("rf", 40, 12, 8), ("rf", 30, 12, 15), ("rf", 20, 10, 20)):
    PK = np.zeros((len(T), 5))
    for f in range(4): tr = (tf != f) & usek; te = tf == f; m = mk(kind, n, d, ml).fit(K[tr], yk[tr], sample_weight=T.w[tr]); PK[te] = m.predict_proba(K[te]); nn = sum(e.tree_.node_count for e in m.estimators_)
    te = real & (tf >= 0) & ~isg_ & (T.tot >= 2e4).to_numpy() & (T["first"] >= 0).to_numpy(); fr = T["first"].to_numpy()[te]; px = P[fr]; okx = ~np.isnan(px[:, 0]); te = np.flatnonzero(te)[okx]; fr = fr[okx]; yy = yk[te]
    x = (np.log(P[fr] + 1e-9) + B1[(L["T"][fr] >= 1.5).astype(int)]).argmax(1); k = PK[te].argmax(1); cf = PK[te].max(1); print(f"== {kind} {n} trees depth {d} min leaf {ml} | nodes {nn} = {nn * 16 / 1e6:.2f} MB | flows {len(te)}", {CL[c]: int((yy == c).sum()) for c in range(5)})
    print("  first look, XGBoost (userspace):", {CL[c]: round(float(np.mean(x[yy == c] == c)), 3) for c in range(5)}, "all", round(float(np.mean(x == yy)), 4)); print("  first look, kernel model alone: ", {CL[c]: round(float(np.mean(k[yy == c] == c)), 3) for c in range(5)}, "all", round(float(np.mean(k == yy)), 4))
    for th in (.85, .9, .95):
        s = cf >= th; z = np.where(s, k, x); print(f"  kernel decides when its vote share >= {th}: takes {s.mean():.3f} of flows, right on those {np.mean(k[s] == yy[s]):.4f} (XGBoost on the same flows {np.mean(x[s] == yy[s]):.4f}) | combined:", {CL[c]: round(float(np.mean(z[yy == c] == c)), 3) for c in range(5)}, "all", round(float(np.mean(z == yy)), 4))
