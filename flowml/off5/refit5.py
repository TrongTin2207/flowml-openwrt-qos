"""bias per class and age from OOF, final model -> off5.fcm, kernel fallback RF (20 features of flowml) -> rf5.pkl/json"""
from data5 import *; from itertools import product; from sklearn.metrics import f1_score
L = load5(); y, X, n = L["y"], L["X"], len(L["y"]); w = L["w"].copy(); tw = [w[y == c].sum() for c in range(5)]
for c in (1, 2, 4): w[y == c] *= max(1, .5 * tw[3] / tw[c])
B = [np.array([0, .5, 1.5, 0, 1.75]), np.array([0, 1.75, 0, 0, 0])]      # final5.py on grouped CV
import struct; hold = set("fil:" + pd.read_csv(H / "data/hold.csv").key); last = L["last"]; tX, tw_, tb = tunnels(); HO = np.isin(L["base"], list(hold)); print("held-out rows", HO.sum(), "tunnel rows", len(tw_))
use = (y >= 0) & (L["now"] >= 3000) & ~HO; hp = dict(n_estimators=200, max_depth=6, learning_rate=.08, subsample=.7, colsample_bytree=.2, min_child_weight=3, reg_lambda=5, n_jobs=16, objective="multi:softprob", base_score=.5)
def fitm(tk): a = np.concatenate([w[use], tw_[tk]]); return xgb.XGBClassifier(**hp, num_class=5).fit(np.vstack([X[use], tX[tk]]), np.concatenate([y[use], np.zeros(tk.sum(), int)]), sample_weight=a / a.mean())
for nm, tk in (("no tunnel rows", np.zeros(len(tb), bool)), ("tunnels of other batches", ~np.isin(tb, ["o4", "i1"]))):
    m = fitm(tk); q = (np.log(m.predict_proba(tX[np.isin(tb, ["o4", "i1"])]) + 1e-9) + B[1]).argmax(1); print(nm, "-> tunnels of o4, i1:", {CL[i]: int((q == i).sum()) for i in range(5)}, flush=True)
m = fitm(np.ones(len(tb), bool)); s = last[HO[last] & (L["tot"][last] >= 2e4)]; q = (np.log(m.predict_proba(X[s]) + 1e-9) + B[1]).argmax(1); from sklearn.metrics import confusion_matrix; print("held-out files, last answer (rows truth, columns", CL, ")\n", confusion_matrix(y[s], q, labels=range(5)))
tr = json.loads(m.get_booster().save_raw("json"))["learner"]["gradient_booster"]["model"]; root, nd = [], []
for t in tr["trees"]:
    o = len(nd); root.append(o)
    for l, r, f, v in zip(t["left_children"], t["right_children"], t["split_indices"], t["split_conditions"]): nd.append((-1, v, 0, 0) if l == -1 else (f, v, l + o, r + o))
with open(H / "off5b.fcm", "wb") as f: f.write(struct.pack("<4siii", b"FCM5", X.shape[1], len(root), len(nd))); f.write(np.concatenate(B).astype("<f4").tobytes()); f.write(np.array(root, "<i4").tobytes()); f.write(np.array(nd, dtype=[("f", "<i4"), ("v", "<f4"), ("l", "<i4"), ("r", "<i4")]).tobytes())
print("nodes", len(nd))
