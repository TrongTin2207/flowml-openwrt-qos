"""does the model call game/app-updater style downloads (several connections, piece after piece) Other?  hosts never trained on.
ev12.py: current recipe (final11) on all par rows; then 2 folds: half the hosts of par rows + half the pi sessions in training, rest tested"""
from common9 import *; import common9 as C
C.setup("drop"); B0[:] = [[0, 0, .5, 0, .5], [0, 1.25, 0, 0, 0]]; y, use = C.y, C.use; HO = np.isin(L["base"], list(hold))
Z = np.load(H / "data/pi_rows.npz", allow_pickle=True); P = np.load(H / "data/par_rows.npz", allow_pickle=True); zx, zy, zs, zT, zt, zi = (Z[k] for k in ("X", "y", "ses", "T", "tot", "id")); px, pT, ph, pi_, pt = (P[k] for k in ("X", "T", "host", "id", "tot"))
half = np.array([sum(map(ord, str(q))) % 2 for q in zs]); hs = sorted(set(ph)); hh = np.array([hs.index(q) % 2 for q in ph]); print("hosts fold 0:", hs[0::2], "fold 1:", hs[1::2])
lastz = np.zeros(len(zy), bool); lastz[list({q: j for j, q in enumerate(zi)}.values())] = True; lastp = np.zeros(len(px), bool); lastp[list({q: j for j, q in enumerate(pi_)}.values())] = True
def base():
    U = live("data/live/rows3.csv"); k, T, V = U; u = np.array(["192.168.1.125|1254|91.189.91.107" in q for q in k]); V = V[u]; V[:, 187:220] = -1
    k5, T5, V5 = live("data/live/rows5.csv"); t5 = np.array(["41641|192.168.101.218" in q for q in k5]); s5 = np.array([q.startswith("TCP|192.168.1.125") and q.split("|")[4] == "443" for q in k5]) & (np.expm1(V5[:, 7]) + np.expm1(V5[:, 9]) < 1e5); mt = np.array(["192.168.1.125|56509|74.125.250.243|3478" in q for q in k5])
    o = negs(["data/live/rows1.csv"]) + [(V, np.zeros(len(V), int), np.full(len(V), 10 / np.sqrt(len(V))))]
    for sel, ww in ((t5, 10), (s5, 2)): o.append((V5[sel], np.zeros(sel.sum(), int), ww / np.sqrt(cnt(k5[sel]))))
    o.append((V5[mt], np.full(mt.sum(), 4), 10 / np.sqrt(cnt(k5[mt])))); return o
BASE = base(); tr = np.flatnonzero(use & ~HO); ta = ~np.isin("fil:" + ak, list(hold)); tg = np.ones(len(gy), bool)
def rep(nm, m, pe, ze):
    q = pr(m, px[pe], pT[pe]); a = pT[pe]; o = {f"age<{hi}": round(float(np.mean(q[(a >= lo) & (a < hi)] == 0)), 3) for lo, hi in ((0, 5), (5, 20), (20, 60), (60, 999))}
    fl = pd.DataFrame(dict(id=pi_[pe], ok=q == 0)).groupby("id").ok.mean(); z = pr(m, zx[ze], zT[ze]); b = zt[ze] >= 2e5
    i = L["last"][HO[L["last"]] & (L["tot"][L["last"]] >= 2e4)]; f = pr(m, X[i], L["T"][i])
    print(nm, "| par downloads: rows right", round(float(np.mean(q == 0)), 3), o, "last answer", f"{int((q[lastp[pe]] == 0).sum())}/{int(lastp[pe].sum())}", "flows mostly right", f"{int((fl > .5).sum())}/{len(fl)}", "| wrong go to", pd.Series([CL[c] for c in q[q != 0]]).value_counts().to_dict(),
          "| pi sessions every answer", {CL[c]: round(float(np.mean(z[b & (zy[ze] == c)] == c)), 3) for c in (0, 3)}, "last", {CL[c]: f"{int((z[b & lastz[ze] & (zy[ze] == c)] == c).sum())}/{int((b & lastz[ze] & (zy[ze] == c)).sum())}" for c in (0, 3)}, "| held-out files", {CL[c]: f"{int((f[y[i] == c] == c).sum())}/{int((y[i] == c).sum())}" for c in range(5)}, flush=True)
sc = .15 * tw[3] / Z["w"].sum(); m = C.fit9(tr, ta, tg, BASE + [(zx, zy, Z["w"] * sc)]); rep("now (final11 recipe, pi rows in-sample)", m, np.ones(len(px), bool), np.ones(len(zy), bool))
for PW in (.10, .25):
    for s in (0, 1):
        a = half == s; b = hh == s; m = C.fit9(tr, ta, tg, BASE + [(zx[a], zy[a], Z["w"][a] * .15 * tw[3] / Z["w"][a].sum()), (px[b], np.zeros(b.sum(), int), P["w"][b] * PW * tw[3] / P["w"][b].sum())]); rep(f"weight {PW} fold {s}: other hosts + other pi sessions", m, ~b, ~a)
    for s in (0, 1): a = half == s; m = C.fit9(tr, ta, tg, BASE + [(zx[a], zy[a], Z["w"][a] * .15 * tw[3] / Z["w"][a].sum())]) if PW == .10 else None; m is not None and rep(f"no par rows, fold {s}", m, hh != s, ~a)
