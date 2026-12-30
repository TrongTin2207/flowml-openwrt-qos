# final11 + Discord video call of the user (RTVideo) + downloads over several connections at once, piece after piece (par_dl.py on the pi, 2026-12-18): Other
import struct; from common9 import *; import common9 as C
C.setup("drop"); B0[:] = [[0, 0, .5, 0, .5], [0, 1.25, 0, 0, 0]]; y, use = C.y, C.use; Z = np.load(H / "data/pi_rows.npz", allow_pickle=True); P = np.load(H / "data/par_rows.npz", allow_pickle=True); HO = np.isin(L["base"], list(hold)); sc = .15 * tw[3] / Z["w"].sum()
def pc(fn): k, T, V = live(fn); u = np.array(["192.168.1.125|1254|91.189.91.107" in q for q in k]); V = V[u]; V[:, 187:220] = -1; return V
U = pc("data/live/rows3.csv"); parts = negs(["data/live/rows1.csv"]) + [(P["X"], P["y"], P["w"] * .10 * tw[3] / P["w"].sum()), (Z["X"], Z["y"], Z["w"] * sc), (U, np.zeros(len(U), int), np.full(len(U), 10 / np.sqrt(len(U))))]
k5, T5, V5 = live("data/live/rows5.csv"); t5 = np.array(["41641|192.168.101.218" in q for q in k5]); s5 = np.array([q.startswith("TCP|192.168.1.125") and q.split("|")[4] == "443" for q in k5]) & (np.expm1(V5[:, 7]) + np.expm1(V5[:, 9]) < 1e5)
for sel, ww in ((t5, 10), (s5, 2)): parts.append((V5[sel], np.zeros(sel.sum(), int), ww / np.sqrt(cnt(k5[sel]))))     # the user's PC: confirmed to play no game
mt = np.array(["192.168.1.125|56509|74.125.250.243|3478" in q for q in k5]); HALF = len(sys.argv) > 3 and sys.argv[3] == "half"; mt_tr = mt & (T5 < np.median(T5[mt])) if HALF else mt; parts.append((V5[mt_tr], np.full(mt_tr.sum(), 4), 10 / np.sqrt(cnt(k5[mt_tr]))))     # Google Meet voice call, label given by the user
kd, Td, Vd = live("data/live/rows_par.csv"); MODE = sys.argv[3] if len(sys.argv) > 3 else "all"; da = np.array(["192.168.1.125|56259|104.29.139.191|19317" in q for q in kd]); db = np.array(["192.168.1.125|58387|104.29.133.170|19325" in q for q in kd]); dtr = da if MODE == "a" else da | (db & (Td < np.median(Td[db]))) if MODE == "dhalf" else da | db; dte = db & ~dtr     # Discord video call on the user's PC, label given by the user: RTVideo
parts.append((Vd[dtr], np.full(dtr.sum(), 2), 10 / np.sqrt(cnt(kd[dtr])))); print("Discord rows", int(da.sum()), int(db.sum()), "trained on", int(dtr.sum()))
print("PC rows added", int(t5.sum()), int(s5.sum())); m = C.fit9(np.flatnonzero(use & ~HO), ~np.isin("fil:" + ak, list(hold)), np.ones(len(gy), bool), parts); tj = json.loads(m.get_booster().save_raw("json"))["learner"]["gradient_booster"]["model"]; root, nd = [], []
for t in tj["trees"]:
    o = len(nd); root.append(o)
    for l, r, f, v in zip(t["left_children"], t["right_children"], t["split_indices"], t["split_conditions"]): nd.append((-1, v, 0, 0) if l == -1 else (f, v, l + o, r + o))
used = {n[0] for n in nd if n[0] >= 0}; print("splits on protocol/port/subnet features:", len(used & set(DROP)), "features used", len(used))
with open(H / sys.argv[2], "wb") as f: f.write(struct.pack("<4siii", b"FCM5", X.shape[1], len(root), len(nd))); f.write(B0.astype("<f4").tobytes()); f.write(np.array(root, "<i4").tobytes()); f.write(np.array(nd, dtype=[("f", "<i4"), ("v", "<f4"), ("l", "<i4"), ("r", "<i4")]).tobytes())
i = L["last"][HO[L["last"]] & (L["tot"][L["last"]] >= 2e4)]; q = pr(m, X[i], L["T"][i]); print("held-out files:", {CL[c]: f"{int((q[y[i] == c] == c).sum())}/{int((y[i] == c).sum())}" for c in range(5)}, "nodes", len(nd))
if HALF: z = mt & ~mt_tr; print("second half of the Meet call", pd.Series([CL[c] for c in pr(m, V5[z], T5[z])]).value_counts().to_dict())

if dte.any(): print("Discord rows not trained on:", pd.Series([CL[c] for c in pr(m, Vd[dte], Td[dte])]).value_counts().to_dict(), "by age", [(round(float(t)), CL[c]) for t, c in zip(Td[dte], pr(m, Vd[dte], Td[dte]))][:40])
