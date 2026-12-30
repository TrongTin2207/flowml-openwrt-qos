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
if sys.argv[1].startswith("eval"):
    k2, T2, V2 = live("data/live/rows2.csv"); a, b = next(iter(GroupKFold(4).split(y, groups=L["app"]))); tr = a[use[a]]; te = b[use[b] & last[b] & (L["tot"][b] >= 1e5)]; s = set(L["app"][b]); ta = np.array([q not in s for q in aapp]); tg = np.array([q not in s for q in gapp]); lt = ~tg
    for nm, g in (("old recipe", None), ("with long flows", tg)):
        m = fitm(tr, ta, g, negs(["data/live/rows1.csv"])); q = pr(m, X[te], L["T"][te]); sr = L["src"][te]; print("==", nm, "| unseen apps:", " ".join(f"{z} {CL[c]} {np.mean(q[(sr == z) & (y[te] == c)] == c):.3f}" for z in ("fil", "live") for c in (0, 3)), "| synthetic long, unseen apps:", " ".join(f"{CL[c]} {np.mean(pr(m, GX[lt & (gy == c)], np.full((lt & (gy == c)).sum(), 99.)) == c):.3f}" for c in (0, 3)), flush=True)
        for nm2, p in (("ubuntu", "91.189.91.107"), ("tunnel .125", "41641|192.168.101.218"), ("game .207", "43.169.21.10")): z = np.array([p in q for q in k2]); q = pr(m, V2[z], T2[z]); print("  ", nm2, {CL[c]: int((q == c).sum()) for c in range(5) if (q == c).any()}, flush=True)
else:
    HO = np.isin(L["base"], list(hold)); parts = negs([f for f in sys.argv[3].split(",") if f])
    if len(sys.argv) > 4: z = np.load(H / sys.argv[4], allow_pickle=True); parts.append((z["X"], z["y"], z["w"])); print("pi rows", len(z["y"]))
    m = fitm(np.flatnonzero(use & ~HO), ~np.isin("fil:" + ak, list(hold)), np.ones(len(gy), bool), parts); tj = json.loads(m.get_booster().save_raw("json"))["learner"]["gradient_booster"]["model"]; root, nd = [], []
    for t in tj["trees"]:
        o = len(nd); root.append(o)
        for l, r, f, v in zip(t["left_children"], t["right_children"], t["split_indices"], t["split_conditions"]): nd.append((-1, v, 0, 0) if l == -1 else (f, v, l + o, r + o))
    with open(H / sys.argv[2], "wb") as f: f.write(struct.pack("<4siii", b"FCM5", X.shape[1], len(root), len(nd))); f.write(B0.astype("<f4").tobytes()); f.write(np.array(root, "<i4").tobytes()); f.write(np.array(nd, dtype=[("f", "<i4"), ("v", "<f4"), ("l", "<i4"), ("r", "<i4")]).tobytes())
    i = L["last"][HO[L["last"]] & (L["tot"][L["last"]] >= 2e4)]; q = pr(m, X[i], L["T"][i]); print("held-out files:", {CL[c]: f"{int((q[y[i] == c] == c).sum())}/{int((y[i] == c).sum())}" for c in range(5)}, "nodes", len(nd))
