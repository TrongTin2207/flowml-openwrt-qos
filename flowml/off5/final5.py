"""bias per class and age from OOF, final model -> off5.fcm, kernel fallback RF (20 features of flowml) -> rf5.pkl/json"""
from data5 import *; from itertools import product; from sklearn.metrics import f1_score
L = load5(); y, X, n = L["y"], L["X"], len(L["y"]); w = L["w"].copy(); tw = [w[y == c].sum() for c in range(5)]
for c in (1, 2, 4): w[y == c] *= max(1, .5 * tw[3] / tw[c])
last = L["last"]; LP = {g: np.log(np.load(H / f"data/cv_{g}_0.5.npz")["P"] + 1e-6) for g in ("base", "app")}
def pts(tm):
    ix = {}; [ix.__setitem__(L["id"][j], j) for j in np.flatnonzero(L["T"] <= tm)]; s = last[(y[last] >= 0) & (L["tot"][last] >= 2e4)]; e = np.array([ix.get(L["id"][i], -1) for i in s]); return e[e >= 0]
def score(e, b):
    r = []
    for g in LP:
        q = (LP[g][e] + b).argmax(1); fl = L["src"][e] == "fil"; r.append(f1_score(y[e][fl], q[fl], labels=range(5), average="macro")); r.append(f1_score(y[e][~fl], q[~fl], labels=[0, 3], average="macro"))
    return np.mean(r)
B = []
for tm in (1.5, 1e9):
    e = pts(tm); b = np.zeros(5); best = score(e, b); s0 = best
    for _ in range(3):
        for c in (3, 2, 4, 1):
            for v in np.arange(-.5, 2.01, .25):
                t = b.copy(); t[c] = v; s = score(e, t)
                if s > best + 5e-4: best, b = s, t
    print("age <=", tm, "bias", b, f"score {s0:.4f} -> {best:.4f}", flush=True); B.append(b)
    for g in LP:
        for src in ("fil", "live"):
            k = e[(L["src"][e] == src) & (L["tot"][e] >= 1e5)]; q = (LP[g][k] + b).argmax(1); print("  ", g, src, f"acc {np.mean(q == y[k]):.3f}", " ".join(f"{c} P{np.mean(y[k][q == i] == i) if (q == i).any() else 0:.2f}/R{np.mean(q[y[k] == i] == i):.2f}" for i, c in enumerate(CL) if (y[k] == i).any()), flush=True)
use = (y >= 0) & (L["now"] >= 3000); hp = dict(n_estimators=200, max_depth=6, learning_rate=.08, subsample=.7, colsample_bytree=.2, min_child_weight=3, reg_lambda=5, n_jobs=16, objective="multi:softprob", base_score=.5)
m = xgb.XGBClassifier(**hp, num_class=5).fit(X[use], y[use], sample_weight=w[use] / w[use].mean()); tr = json.loads(m.get_booster().save_raw("json"))["learner"]["gradient_booster"]["model"]; root, nd = [], []; assert all(i % 5 == c for i, c in enumerate(tr["tree_info"]))
for t in tr["trees"]:
    o = len(nd); root.append(o)
    for l, r, f, v in zip(t["left_children"], t["right_children"], t["split_indices"], t["split_conditions"]): nd.append((-1, v, 0, 0) if l == -1 else (f, v, l + o, r + o))
import struct
with open(H / "off5.fcm", "wb") as f: f.write(struct.pack("<4siii", b"FCM5", X.shape[1], len(root), len(nd))); f.write(np.concatenate(B).astype("<f4").tobytes()); f.write(np.array(root, "<i4").tobytes()); f.write(np.array(nd, dtype=[("f", "<i4"), ("v", "<f4"), ("l", "<i4"), ("r", "<i4")]).tobytes())
k = np.random.default_rng(0).choice(n, 2000, replace=False); X[k].astype("<f4").tofile(H / "data/chk.x"); m.predict_proba(X[k]).astype("<f4").tofile(H / "data/chk.p"); print("nodes", len(nd), "kB", os.path.getsize(H / "off5.fcm") / 1e3, "nfeat", X.shape[1])
# kernel model: used only when the daemon does not answer in time
from sklearn.ensemble import RandomForestClassifier; import pickle
def ring(fn, ids):
    d = {}
    for l in open(fn):
        a = l.split("|")
        if len(a) < 8: continue
        p = [x.split(",") for x in a[6].split()[:32]]
        if len(p) == 32: d[f"{a[0]}|{a[1]}|{a[2]}|{a[3]}|{a[5]}"] = p
    return d
R_ = ring(H / "data/fil.txt", None); [R_.update(ring(D / f"live/off/{b}.txt", None)) for b, _, _ in LIVE]; s = np.array([i for i in last if y[i] >= 0 and L["id"][i] in R_]); A = np.array([R_[L["id"][i]] for i in s]).astype("f8"); le = np.minimum(A[..., 1] + 14, 1514); it = np.minimum(np.diff(A[..., 0], axis=1) / 1e6, 1.048575); up = A[..., 2].astype(int) & 1
from scipy.stats import skew, kurtosis
def s8(a): sd = a.std(1); return [a.min(1), a.max(1), a.mean(1), sd, np.percentile(a, 25, 1), np.percentile(a, 75, 1), np.nan_to_num(skew(a, axis=1)), np.nan_to_num(kurtosis(a, axis=1))]
du = it.sum(1); F = np.column_stack(s8(le) + s8(it) + [up.mean(1), (le * up).sum(1) / le.sum(1), du, np.where(du > 0, 32 / np.maximum(du, 1e-9), 0)]); ww = w[s] * np.array([1, 3, 3, 1, 3.])[y[s]]
rf = RandomForestClassifier(10, max_depth=14, min_samples_leaf=2, n_jobs=8, random_state=0).fit(F, y[s], sample_weight=ww); names = [f"{a}_{b}" for a in ("len", "iat") for b in ("min", "max", "mean", "std", "q25", "q75", "skew", "kurt")] + ["fwd_ratio", "fwd_bytes_ratio", "duration", "rate"]
pickle.dump(rf, open(H / "rf5.pkl", "wb")); json.dump(dict(N=32, classes=CL, features=names), open(H / "rf5.json", "w")); print("kernel RF rows", len(s))
