import struct; from common9 import *; import common9 as C
C.setup("game"); y, use = C.y, C.use; Z = np.load(H / "data/pi_rows.npz", allow_pickle=True); HO = np.isin(L["base"], list(hold)); sc = .15 * tw[3] / Z["w"].sum()
def pc(fn): k, T, V = live(fn); u = np.array(["192.168.1.125|1254|91.189.91.107" in q for q in k]); V = V[u]; V[:, 187:220] = -1; return V
U = pc("data/live/rows3.csv"); parts = negs(["data/live/rows1.csv"]) + [(Z["X"], Z["y"], Z["w"] * sc), (U, np.zeros(len(U), int), np.full(len(U), 10 / np.sqrt(len(U))))]
m = C.fit9(np.flatnonzero(use & ~HO), ~np.isin("fil:" + ak, list(hold)), np.ones(len(gy), bool), parts); tj = json.loads(m.get_booster().save_raw("json"))["learner"]["gradient_booster"]["model"]; root, nd = [], []
for t in tj["trees"]:
    o = len(nd); root.append(o)
    for l, r, f, v in zip(t["left_children"], t["right_children"], t["split_indices"], t["split_conditions"]): nd.append((-1, v, 0, 0) if l == -1 else (f, v, l + o, r + o))
used = {n[0] for n in nd if n[0] >= 0}; print("splits on protocol/port/subnet features:", len(used & set(DROP)), "features used", len(used))
with open(H / sys.argv[2], "wb") as f: f.write(struct.pack("<4siii", b"FCM5", X.shape[1], len(root), len(nd))); f.write(B0.astype("<f4").tobytes()); f.write(np.array(root, "<i4").tobytes()); f.write(np.array(nd, dtype=[("f", "<i4"), ("v", "<f4"), ("l", "<i4"), ("r", "<i4")]).tobytes())
i = L["last"][HO[L["last"]] & (L["tot"][L["last"]] >= 2e4)]; q = pr(m, X[i], L["T"][i]); print("held-out files:", {CL[c]: f"{int((q[y[i] == c] == c).sum())}/{int((y[i] == c).sum())}" for c in range(5)}, "nodes", len(nd))
