"""usage: train7.py eval | final OUT.fcm LIVE_ROWS.csv[,..] [LABELLED_PI_ROWS.npz]"""
import struct; from data5 import *
L = load5(); y, X = L["y"], L["X"]; w = L["w"].copy(); tw = [w[y == c].sum() for c in range(5)]
for c in (1, 2, 4): w[y == c] *= max(1, .5 * tw[3] / tw[c])
man = pd.read_csv("/home/user/vnpt/data/fil_relabeling/manifest.csv", usecols=["key", "app"]).set_index("key").app
def cnt(s): s = pd.Series(s); return s.groupby(s).transform("size").to_numpy()
i, T, tot, now, AX = rows(H / "data/aug.txt", "aug"); K = pd.read_csv(H / "data/aug_ids.tsv", sep="\t", header=None, names=["id", "key"]).drop_duplicates("id").set_index("id").key; k = np.isin(i, K.index) & (now >= 3000); AX, ak = AX[k], K.loc[i[k]].to_numpy(); aw = 1 / np.sqrt(cnt(i[k])); aw *= w[y == 1].sum() / aw.sum(); aapp = np.array(["fil:" + man[q] for q in ak], object)
i, T, tot, now, GX = rows(H / "data/long.txt", "long"); K = pd.read_csv(H / "data/long_ids.tsv", sep="\t", header=None, names=["id", "y", "app"]).drop_duplicates("id").set_index("id"); k = np.isin(i, K.index) & (T > 12); GX, gy, gapp = GX[k], K.loc[i[k]].y.to_numpy(), K.loc[i[k]].app.to_numpy(object); gw = 1 / np.sqrt(cnt(i[k])); gw *= np.where(gy == 3, 1, 1) * .12 * tw[3] / gw[gy == 0].sum()
tX, tw_, tb = tunnels(); DROP = [2, 3, 4, 5, 152, 157, 158, 159]; FULL = len(sys.argv) > 1 and sys.argv[1] == "evalfull"
if not FULL:
    for A in (X, AX, GX, tX): A[:, DROP] = 0
B0 = np.array([[0, .5, 1.5, 0, 1.75], [0, 1.75, 0, 0, 0]]); hp = dict(n_estimators=200, max_depth=6, learning_rate=.08, subsample=.7, colsample_bytree=.2, min_child_weight=3, reg_lambda=5, n_jobs=20, objective="multi:softprob", base_score=.5, num_class=5)
def live(fn): V = [l.rstrip("\n").split(",") for l in open(H / fn)]; V = [r for r in V if len(r) == 222]; Z = np.array([[float(v) for v in r[2:]] for r in V], "f4"); Z[:, [] if FULL else DROP] = 0; return np.array([r[0] for r in V], object), np.array([float(r[1]) for r in V]), Z
def neg(k): p, c, cp, r_, rp, _ = k.split("|"); return c != "192.168.1.207" and (rp in ("5228", "5223", "9993") or cp in ("41641", "9993", "28489") or r_.startswith(("199.165.136.", "192.200.0.", "172.237.72.")))     # selects training rows whose content the user / service owner confirms is no game, call or video
def fitm(tr, a, g, parts): XX = [X[tr], tX, AX[a]] + ([GX[g]] if g is not None else []) + [p[0] for p in parts]; yy = [y[tr], np.zeros(len(tX), int), np.ones(a.sum(), int)] + ([gy[g]] if g is not None else []) + [p[1] for p in parts]; ww = np.concatenate([w[tr], tw_, aw[a]] + ([gw[g]] if g is not None else []) + [p[2] for p in parts]); return xgb.XGBClassifier(**hp).fit(np.vstack(XX), np.concatenate(yy), sample_weight=ww / ww.mean())
def pr(m, x, t): return (np.log(m.predict_proba(x) + 1e-9) + B0[(t >= 1.5).astype(int)]).argmax(1)
def negs(fns):
    o = []
    for f in fns: k, T, V = live(f); s = np.array([neg(q) for q in k]); o.append((V[s], np.zeros(s.sum(), int), 10 / np.sqrt(cnt(k[s]))))
    return o
hold = set("fil:" + pd.read_csv(H / "data/hold.csv").key); use = (y >= 0) & (L["now"] >= 3000); last = np.zeros(len(y), bool); last[L["last"]] = True
lv = [f for f in ("data/live/rows1.csv",)]; k2, T2, V2 = live("data/live/rows2.csv"); res = []; tests = (("ubuntu", "91.189.91.107", 0), ("tunnel", "41641|192.168.101.218", 0), ("game207", "43.169.21.10", 1))
AB = [(0, 1.5), (1.5, 5), (5, 15), (15, 60), (60, 1e9)]
for nm, g_on in (("base", 0), ("long", 1)):
    P = np.full(len(y), -1); hits = {t[0]: [] for t in tests}; lg = {0: [], 3: []}; gm = []
    for a, b in GroupKFold(4).split(y, groups=L["app"]):
        s = set(L["app"][b]); tr = a[use[a]]; te = b[use[b]]; ta = np.array([q not in s for q in aapp]); tg = np.array([q not in s for q in gapp]); m = fitm(tr, ta, tg if g_on else None, negs(lv)); P[te] = pr(m, X[te], L["T"][te])
        for t, p, c in tests: z = np.array([p in q for q in k2]); hits[t].append(round(float(np.mean(pr(m, V2[z], T2[z]) == c)), 2))
        for c in (0, 3): z = ~tg & (gy == c); lg[c].append(pr(m, GX[z], np.full(z.sum(), 99.)) == c)
        z = ~ta; gm.append(pr(m, AX[z], np.full(z.sum(), 99.)) == 1)
    ok = use & (L["tot"] >= 2e4); big = ok & last & (L["tot"] >= 1e5); print("==", "FULL" if FULL else "STRICT", nm, flush=True)
    for z in ("fil", "live"): print("  last", z, {CL[c]: f"{np.mean(P[big & (L['src'] == z) & (y == c)] == c):.3f} n={int((big & (L['src'] == z) & (y == c)).sum())}" for c in range(5) if (big & (L['src'] == z) & (y == c)).any()})
    print("  by age", {f"{lo}-{hi:g}s": {CL[c]: round(float(np.mean(P[ok & (y == c) & (L["T"] >= lo) & (L["T"] < hi)] == c)), 2) for c in range(5)} for lo, hi in AB})
    print("  synthetic long", {CL[c]: round(float(np.concatenate(v).mean()), 3) for c, v in lg.items()}, "synthetic TCP game", round(float(np.concatenate(gm).mean()), 3), "| real flows, share right per fold", hits, flush=True)
