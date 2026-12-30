"""does synthetic TCP game data help without hurting Other? groups = application; then final model -> off5c.fcm"""
import io, contextlib; from data5 import *
L = load5(); y, X = L["y"], L["X"]; w = L["w"].copy(); tw = [w[y == c].sum() for c in range(5)]
for c in (1, 2, 4): w[y == c] *= max(1, .5 * tw[3] / tw[c])
id_, T, tot, now, AX = rows(H / "data/aug.txt", "aug"); K = pd.read_csv(H / "data/aug_ids.tsv", sep="\t", header=None, names=["id", "key"]).drop_duplicates("id").set_index("id").key; k = np.isin(id_, K.index) & (now >= 3000); id_, AX, AT, atot = id_[k], AX[k], T[k], tot[k]; akey = K.loc[id_].to_numpy(); man = pd.read_csv("/home/user/vnpt/data/fil_relabeling/manifest.csv", usecols=["key", "app"]).set_index("key").app; aapp = np.array(["fil:" + man[q] for q in akey], object)
c = pd.Series(id_); aw = 1 / np.sqrt(c.groupby(c).transform("size").to_numpy()); aw *= w[y == 1].sum() / aw.sum(); tX, tw_, tb = tunnels(); B = np.array([[0, .5, 1.5, 0, 1.75], [0, 1.75, 0, 0, 0]]); hp = dict(n_estimators=200, max_depth=6, learning_rate=.08, subsample=.7, colsample_bytree=.2, min_child_weight=3, reg_lambda=5, n_jobs=10, objective="multi:softprob", base_score=.5, num_class=5)
hold = set("fil:" + pd.read_csv(H / "data/hold.csv").key); use = (y >= 0) & (L["now"] >= 3000); src = L["src"]; tcp = X[:, 2] == 0; last = np.zeros(len(y), bool); last[L["last"]] = True; al = np.zeros(len(id_), bool); al[list({s: i for i, s in enumerate(id_)}.values())] = True
def fitm(tr, a): XX = [X[tr], tX] + ([AX[a]] if a is not None else []); yy = [y[tr], np.zeros(len(tX), int)] + ([np.ones(a.sum(), int)] if a is not None else []); ww = np.concatenate([w[tr], tw_] + ([aw[a]] if a is not None else [])); return xgb.XGBClassifier(**hp).fit(np.vstack(XX), np.concatenate(yy), sample_weight=ww / ww.mean())
def pr(m, x, t): return (np.log(m.predict_proba(x) + 1e-9) + B[(t >= 1.5).astype(int)]).argmax(1)
V = [l.rstrip("\n").split(",") for l in open(H / "data/live/rows1.csv")]; V = [r for r in V if len(r) == 222 and "192.168.1.207" not in r[0]]
def neg(k): p, c, cp, r_, rp, _ = k.split("|"); return rp in ("5228", "5223", "9993") or cp in ("41641", "9993", "28489") or r_.startswith(("199.165.136.", "192.200.0.", "172.237.72."))
V = [r for r in V if neg(r[0])]; vk = pd.Series([r[0] for r in V]); vX = np.array([[float(v) for v in r[2:]] for r in V], "f4"); print("live Other rows", len(V), "flows", vk.nunique()); tX = np.vstack([tX, vX]); tw_ = np.concatenate([tw_, 10 / np.sqrt(vk.groupby(vk).transform("size").to_numpy())])
HO = np.isin(L["base"], list(hold)); m = fitm(np.flatnonzero(use & ~HO), ~np.isin("fil:" + akey, list(hold))); import struct; tr = json.loads(m.get_booster().save_raw("json"))["learner"]["gradient_booster"]["model"]; root, nd = [], []
for t in tr["trees"]:
    o = len(nd); root.append(o)
    for l, r, f, v in zip(t["left_children"], t["right_children"], t["split_indices"], t["split_conditions"]): nd.append((-1, v, 0, 0) if l == -1 else (f, v, l + o, r + o))
with open(H / "off5d.fcm", "wb") as f: f.write(struct.pack("<4siii", b"FCM5", X.shape[1], len(root), len(nd))); f.write(B.astype("<f4").tobytes()); f.write(np.array(root, "<i4").tobytes()); f.write(np.array(nd, dtype=[("f", "<i4"), ("v", "<f4"), ("l", "<i4"), ("r", "<i4")]).tobytes())
i = L["last"][HO[L["last"]] & (L["tot"][L["last"]] >= 2e4)]; q = pr(m, X[i], L["T"][i]); print("held-out files:", {CL[c]: f"{int((q[y[i] == c] == c).sum())}/{int((y[i] == c).sum())}" for c in range(5)}, "nodes", len(nd))
