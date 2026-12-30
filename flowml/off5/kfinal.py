"""kernel model: RandomForest on the 33 integer first-packet features (+ packet count) -> flowml blob"""
from kdata import *; from sklearn.ensemble import RandomForestClassifier; import struct
C.setup("drop"); T = ktable(); K = np.stack(T.K); yk = T.y.to_numpy(); usek = np.array([bool(C.use[j]) if j >= 0 else True for j in T.j]); ho = np.isin(T.base, list(hold)).astype(bool); tr = usek & ~ho
m = RandomForestClassifier(n_estimators=30, max_depth=12, min_samples_leaf=15, max_features=.35, n_jobs=22, random_state=0).fit(K[tr], yk[tr], sample_weight=T.w[tr]); FP = 32
PRIO = {"Other": 0x10040, "Game": 0x10010, "RTVideo": 0x10020, "VStream": 0x10030, "Voice": 0x10010}; feats = [(7, 0, 0, 0)] + [(13, 0, 0, i) for i in range(33)]; roots, nodes, leaves = [], [], []
for e in m.estimators_:
    t = e.tree_; roots.append(len(nodes)); stack = [(0, None)]
    while stack:
        i, fix = stack.pop(); me = len(nodes)
        if fix is not None: nodes[fix][1] = me
        if t.children_left[i] == -1: v = t.value[i][0]; nodes.append([0, len(leaves), 0xff]); leaves.append(np.rint(v / v.sum() * 255).astype(np.uint8))
        else: nodes.append([int(np.floor(float(t.threshold[i]) * (1 << FP))), 0, int(t.feature[i])]); stack.append((t.children_right[i], me)); stack.append((t.children_left[i], None))
al = lambda b: b + bytes((-len(b)) % 8); fb = al(b"".join(struct.pack("<4B", *f) for f in feats)); cb = al(b"".join(struct.pack("<12sII", c.encode(), PRIO[c], PRIO[c]) for c in CL)); rb = al(struct.pack(f"<{len(roots)}I", *roots)); nb = al(b"".join(struct.pack("<qIB3x", *n) for n in nodes)); lb = np.stack(leaves).tobytes()
tot = 48 + len(fb) + len(cb) + len(rb) + len(nb) + len(lb); open(H / "k5.blob", "wb").write(struct.pack("<IHBBHHHhIIII16x", 0x4c4d4c46, 1, 1, 5, len(feats), 32, 6, 0, len(roots), len(nodes), len(leaves), tot) + fb + cb + rb + nb + lb); print("k5.blob", tot, "bytes, trees", len(roots), "nodes", len(nodes))
# the C evaluator on the same flows: must give the sklearn answer
import tempfile; s = np.flatnonzero((T.kind == "real").to_numpy())[::7][:6000]; P = m.predict_proba(K[s]); np.savez(H / "data/kcheck.npz", ids=T.id.to_numpy()[s], cls=P.argmax(1), conf=P.max(1))
i = np.flatnonzero(ho & (T.kind == "real").to_numpy() & (T.tot >= 2e4).to_numpy()); p = m.predict_proba(K[i]); q = p.argmax(1); print("held-out files, kernel alone:", {CL[c]: f"{int((q[yk[i] == c] == c).sum())}/{int((yk[i] == c).sum())}" for c in range(5)}, "| vote >= .9:", {CL[c]: f"{int((q[(yk[i] == c) & (p.max(1) >= .9)] == c).sum())}/{int(((yk[i] == c) & (p.max(1) >= .9)).sum())}" for c in range(5)})
