"""does synthetic TCP game data help without hurting Other? groups = application; then final model -> off5c.fcm"""
import io, contextlib; from data5 import *
L = load5(); y, X = L["y"], L["X"]; w = L["w"].copy(); tw = [w[y == c].sum() for c in range(5)]
for c in (1, 2, 4): w[y == c] *= max(1, .5 * tw[3] / tw[c])
id_, T, tot, now, AX = rows(H / "data/aug.txt", "aug"); K = pd.read_csv(H / "data/aug_ids.tsv", sep="\t", header=None, names=["id", "key"]).drop_duplicates("id").set_index("id").key; k = np.isin(id_, K.index) & (now >= 3000); id_, AX, AT, atot = id_[k], AX[k], T[k], tot[k]; akey = K.loc[id_].to_numpy(); man = pd.read_csv("/home/user/vnpt/data/fil_relabeling/manifest.csv", usecols=["key", "app"]).set_index("key").app; aapp = np.array(["fil:" + man[q] for q in akey], object)
c = pd.Series(id_); aw = 1 / np.sqrt(c.groupby(c).transform("size").to_numpy()); aw *= w[y == 1].sum() / aw.sum(); tX, tw_, tb = tunnels(); B = np.array([[0, .5, 1.5, 0, 1.75], [0, 1.75, 0, 0, 0]]); hp = dict(n_estimators=200, max_depth=6, learning_rate=.08, subsample=.7, colsample_bytree=.2, min_child_weight=3, reg_lambda=5, n_jobs=10, objective="multi:softprob", base_score=.5, num_class=5)
hold = set("fil:" + pd.read_csv(H / "data/hold.csv").key); use = (y >= 0) & (L["now"] >= 3000); src = L["src"]; tcp = X[:, 2] == 0; last = np.zeros(len(y), bool); last[L["last"]] = True; al = np.zeros(len(id_), bool); al[list({s: i for i, s in enumerate(id_)}.values())] = True
def fitm(tr, a): XX = [X[tr], tX] + ([AX[a]] if a is not None else []); yy = [y[tr], np.zeros(len(tX), int)] + ([np.ones(a.sum(), int)] if a is not None else []); ww = np.concatenate([w[tr], tw_] + ([aw[a]] if a is not None else [])); return xgb.XGBClassifier(**hp).fit(np.vstack(XX), np.concatenate(yy), sample_weight=ww / ww.mean())
def pr(m, x, t): return (np.log(m.predict_proba(x) + 1e-9) + B[(t >= 1.5).astype(int)]).argmax(1)
gp = L["app"]; ga = sorted(set(aapp)); R_ = {0: [], 1: []}; ap = {0: [], 1: []}
folds = list(GroupKFold(4).split(y, groups=gp))
for a, b in folds:
    tr = a[use[a]]; te = b[use[b] & last[b] & (L["tot"][b] >= 2e4)]; s = set(gp[b]); ta = np.array([q in s for q in aapp])
    for v in (0, 1): m = fitm(tr, ~ta if v else None); R_[v].append((te, pr(m, X[te], L["T"][te]))); e = ta & al; ap[v].append((pr(m, AX[e], AT[e]) if e.any() else np.zeros(0, int)))
for v in (0, 1):
    i = np.concatenate([r[0] for r in R_[v]]); q = np.concatenate([r[1] for r in R_[v]]); z = np.concatenate(ap[v]); f = src[i] == "fil"; print("with" if v else "without", "synthetic TCP games | unseen apps: synthetic TCP game recall", f"{np.mean(z == 1):.2f} (n {len(z)})", "| fil recall", " ".join(f"{CL[c]} {np.mean(q[f & (y[i] == c)] == c):.3f}" for c in range(5)), "| Other called Game: fil TCP", int(((q == 1) & (y[i] == 0) & f & tcp[i]).sum()), "of", int(((y[i] == 0) & f & tcp[i]).sum()), "live", int(((q == 1) & (y[i] == 0) & ~f).sum()), "of", int(((y[i] == 0) & ~f).sum()), "| live VStream", f"{np.mean(q[~f & (y[i] == 3)] == 3):.3f}", flush=True)
HO = np.isin(L["base"], list(hold)); m = fitm(np.flatnonzero(use & ~HO), ~np.isin("fil:" + akey, list(hold))); import struct; tr = json.loads(m.get_booster().save_raw("json"))["learner"]["gradient_booster"]["model"]; root, nd = [], []
for t in tr["trees"]:
    o = len(nd); root.append(o)
    for l, r, f, v in zip(t["left_children"], t["right_children"], t["split_indices"], t["split_conditions"]): nd.append((-1, v, 0, 0) if l == -1 else (f, v, l + o, r + o))
with open(H / "off5c.fcm", "wb") as f: f.write(struct.pack("<4siii", b"FCM5", X.shape[1], len(root), len(nd))); f.write(B.astype("<f4").tobytes()); f.write(np.array(root, "<i4").tobytes()); f.write(np.array(nd, dtype=[("f", "<i4"), ("v", "<f4"), ("l", "<i4"), ("r", "<i4")]).tobytes())
i = L["last"][HO[L["last"]] & (L["tot"][L["last"]] >= 2e4)]; q = pr(m, X[i], L["T"][i]); print("held-out files:", {CL[c]: f"{int((q[y[i] == c] == c).sum())}/{int((y[i] == c).sum())}" for c in range(5)}, "nodes", len(nd))
