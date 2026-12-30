"""usage: cv5.py base|app MULT   class weights: rare classes lifted to MULT x the VStream weight"""
from data5 import *
g, mult = sys.argv[1], float(sys.argv[2]); L = load5(); y, X, n = L["y"], L["X"], len(L["y"]); w = L["w"].copy()
tw = [w[y == c].sum() for c in range(5)]; print("weight per class", np.round(tw))
for c in (1, 2, 4): w[y == c] *= max(1, mult * tw[3] / tw[c])
use = (y >= 0) & (L["now"] >= 3000); hp = dict(n_estimators=200, max_depth=6, learning_rate=.08, subsample=.7, colsample_bytree=.2, min_child_weight=3, reg_lambda=5, n_jobs=8, objective="multi:softprob")
P = np.zeros((n, 5), "f4")
for a, b in GroupKFold(6).split(y, groups=L[g]): a = a[use[a]]; P[b] = xgb.XGBClassifier(**hp, num_class=5).fit(X[a], y[a], sample_weight=w[a] / w[a].mean()).predict_proba(X[b])
np.savez(H / f"data/cv_{g}_{mult}.npz", P=P)
from sklearn.metrics import confusion_matrix
def rep(nm, s, q):
    cm = confusion_matrix(y[s], q, labels=range(5)); r = np.diag(cm) / np.maximum(cm.sum(1), 1); p = np.diag(cm) / np.maximum(cm.sum(0), 1); ok = cm.sum(1) > 0; f = 2 * r * p / np.maximum(r + p, 1e-9)
    print(f"{nm}: n {len(s)} acc {np.diag(cm).sum() / len(s):.3f} macroF1 {f[ok].mean():.3f} | " + " ".join(f"{c} P{p[i]:.2f}/R{r[i]:.2f}({cm[i].sum()})" for i, c in enumerate(CL) if ok[i])); print(cm, flush=True)
last = L["last"]
for src in ("fil", "live"):
    for lo in (2e4, 1e5):
        s = last[(L["src"][last] == src) & (y[last] >= 0) & (L["tot"][last] >= lo)]; rep(f"[{g} x{mult}] {src} >= {lo:.0e} B, last answer", s, P[s].argmax(1))
    for tm in (1, 3, 10):
        ix = {}; [ix.__setitem__(L["id"][j], j) for j in np.flatnonzero(L["T"] <= tm)]; s = last[(L["src"][last] == src) & (y[last] >= 0) & (L["tot"][last] >= 1e5)]; e = np.array([ix.get(L["id"][i], -1) for i in s]); k = e >= 0; q = P[e[k]].argmax(1); t = y[s][k]
        print(f"   age {tm} s: answered {k.mean():.2f} recall " + " ".join(f"{c} {np.mean(q[t == i] == i):.2f}" for i, c in enumerate(CL) if (t == i).any()))
