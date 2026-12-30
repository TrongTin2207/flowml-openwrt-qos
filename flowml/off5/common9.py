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
B0 = np.array([[0, .5, 1.5, 0, 1.75], [0, 1.75, 0, 0, 0]]); hp = dict(n_estimators=200, max_depth=6, learning_rate=.08, subsample=.7, colsample_bytree=.2, min_child_weight=3, reg_lambda=5, n_jobs=11, objective="multi:softprob", base_score=.5, num_class=5)
def live(fn): V = [l.rstrip("\n").split(",") for l in open(H / fn)]; V = [r for r in V if len(r) == 222]; Z = np.array([[float(v) for v in r[2:]] for r in V], "f4"); Z[:, [] if FULL else DROP] = 0; return np.array([r[0] for r in V], object), np.array([float(r[1]) for r in V]), Z
def neg(k): p, c, cp, r_, rp, _ = k.split("|"); return c != "192.168.1.207" and (rp in ("5228", "5223", "9993") or cp in ("41641", "9993", "28489") or r_.startswith(("199.165.136.", "192.200.0.", "172.237.72.")))     # selects training rows whose content the user / service owner confirms is no game, call or video
def fitm(tr, a, g, parts): XX = [X[tr], tX, AX[a]] + ([GX[g]] if g is not None else []) + [p[0] for p in parts]; yy = [y[tr], np.zeros(len(tX), int), np.ones(a.sum(), int)] + ([gy[g]] if g is not None else []) + [p[1] for p in parts]; ww = np.concatenate([w[tr], tw_, aw[a]] + ([gw[g]] if g is not None else []) + [p[2] for p in parts]); return xgb.XGBClassifier(**hp).fit(np.vstack(XX), np.concatenate(yy), sample_weight=ww / ww.mean())
def pr(m, x, t): return (np.log(m.predict_proba(x) + 1e-9) + B0[(t >= 1.5).astype(int)]).argmax(1)
def negs(fns):
    o = []
    for f in fns: k, T, V = live(f); s = np.array([neg(q) for q in k]); o.append((V[s], np.zeros(s.sum(), int), 10 / np.sqrt(cnt(k[s]))))
    return o
hold = set("fil:" + pd.read_csv(H / "data/hold.csv").key); use = (y >= 0) & (L["now"] >= 3000); last = np.zeros(len(y), bool); last[L["last"]] = True

from aug_dev import dev_rows
DX, ds, dw, dm = dev_rows(L); DX[:, DROP] = 0; rr = np.random.default_rng(3); kk = (y[ds] >= 0) & ((y[ds] != 0) | (dm == 1) | (rr.random(len(ds)) < .35)); DX, ds, dw, dm = DX[kk], ds[kk], dw[kk], dm[kk]
# flows of the game service itself, in game captures, that the labels call Other: small packets both ways, long-lived, not web/CDN (label clean-up only, the model never sees ports)
gap = list(set(L["app"][y == 1])); prt = np.array([int(i.split("|")[2]) for i in L["id"]]); cand = set(L["id"][L["last"]][(y[L["last"]] == 0) & np.isin(L["app"][L["last"]], gap) & (L["src"][L["last"]] == "fil") & (L["T"][L["last"]] > 20) & (L["tot"][L["last"]] >= 2e4) & (X[L["last"], 11] < 700) & (X[L["last"], 10] < 400) & ~np.isin(prt[L["last"]], [443, 80, 53, 8000])]); isg = np.array([i in cand for i in L["id"]])
def setup(mode):
    """mode keep | drop | game: what to do with those flows"""
    global y, w, use
    if mode == "drop": use = use & ~isg
    if mode == "game": y = y.copy(); w = w.copy(); w[isg] *= max(1, .5 * tw[3] / tw[1]) * .5; y[isg] = 1
def fit9(tr, ta, tg, parts, dev=True):
    ok = np.zeros(len(y), bool); ok[tr] = True; k = ok[ds] if dev else np.zeros(len(ds), bool)
    XX = [X[tr], tX, AX[ta], GX[tg], DX[k]] + [p[0] for p in parts]; yy = [y[tr], np.zeros(len(tX), int), np.ones(ta.sum(), int), gy[tg], y[ds[k]]] + [p[1] for p in parts]; ww = np.concatenate([w[tr], tw_, aw[ta], gw[tg], (w[ds] * dw)[k]] + [p[2] for p in parts])
    return xgb.XGBClassifier(**hp).fit(np.vstack(XX), np.concatenate(yy), sample_weight=ww / ww.mean())
