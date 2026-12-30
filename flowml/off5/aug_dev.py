"""other devices and mid-flow starts, every class alike. Copy 1: packet overhead and ACK density of another device. Copy 2: the same, and the flow is first seen at a random later sync (its first-32 features are then unknown, -1)."""
from data5 import *
def conv(src, dst, seed, mid):
    r = np.random.default_rng(seed); o, cut = [], []; dev = {}
    for l in open(src):
        a = l.rstrip("\n").split("|")
        if len(a) < 8 or not a[6] or not a[7]: o.append(l); continue
        if a[4] not in dev: dev[a[4]] = (r.uniform(-25, 12), r.uniform(-12, 14), np.exp(r.uniform(np.log(.35), np.log(2.2))))
        od, ou, ra = dev[a[4]]; pk = [q.split(",") for q in a[6].split()]; t = np.array([[float(x) for x in q.split(",")] for q in a[7].split()]); d = np.diff(np.vstack([np.zeros(5), t]), axis=0)
        if (d[:, 1:] < 0).any(): o.append(l); continue
        pk = [(int(p[0]), max(28, int(round(int(p[1]) + (ou if p[2] == "1" else od)))), p[2]) for p in pk]
        ack = (d[:, 1] > 8) & (d[:, 2] < 120 * d[:, 1]) & (a[0] == "TCP"); f = np.where(ack, ra, 1.); d[:, 1] *= f; d[:, 2] *= f; d[:, 2] = np.maximum(d[:, 2] + ou * d[:, 1], 28 * d[:, 1]); d[:, 4] = np.maximum(d[:, 4] + od * d[:, 3], 28 * d[:, 3]); t0 = float(a[5])
        if mid and len(t) > 6 and r.random() < .6:
            k = int(r.integers(2, min(len(t) - 3, 120))); t0 += t[k - 1, 0]; tt = t[k:, 0] - t[k - 1, 0]; s = np.array([sum(p[2] == "1" for p in pk), sum(p[1] for p in pk if p[2] == "1"), sum(p[2] != "1" for p in pk), sum(p[1] for p in pk if p[2] != "1")]); v = np.cumsum(d[k:, 1:], 0) + s; cut.append((f"{a[0]}|{a[1]}|{a[2]}|{a[3]}|{t0:.3f}", f"{a[0]}|{a[1]}|{a[2]}|{a[3]}|{a[5]}"))
        else: tt = t[:, 0]; v = np.cumsum(d[:, 1:], 0)
        v = np.rint(v).astype("i8"); o.append("|".join([*a[:5], f"{t0:.3f}", " ".join(f"{p[0]},{p[1]},{p[2]}" for p in pk), " ".join(f"{x:.3f}," + ",".join(map(str, w)) for x, w in zip(tt, v)), *a[8:]]) + "\n")
    Path(dst).write_text("".join(o)); return cut
def dev_rows(L):
    """-> X, index of the source flow's row, weight factor, mid flag"""
    la = {i: j for j, i in enumerate(L["id"])}; cnt = pd.Series(L["id"]).value_counts(); out = []
    for nm, p in [(b, D / f"live/off/{b}.txt") for b, _, _ in LIVE] + [("fil", H / "data/fil.txt")]:
        for m in (0, 1):
            t = H / f"data/dev_{nm}_{m}.txt"; c = t.with_suffix(".cut")
            if not c.exists(): z = conv(p, t, hash((nm, m)) % 1000 if False else sum(map(ord, nm)) * 2 + m, m); pd.DataFrame(z, columns=["new", "old"]).to_csv(c, sep="\t", index=False)
            i, T, tot, now, X = rows(t, t.stem); C = pd.read_csv(c, sep="\t").drop_duplicates("new").set_index("new").old; old = np.array([C.get(q, q) if m else q for q in i], object) if m else i
            k = np.array([(q in la) for q in old]) & (tot >= 15000); k &= np.array([q in C.index for q in i]) if m else True
            X = X[k].copy(); q = old[k]
            if m: X[:, 187:220] = -1
            n = pd.Series(q); n = n.groupby(n).transform("size").to_numpy(); out.append((X, np.array([la[z] for z in q]), np.sqrt(cnt.loc[q].to_numpy() / n) * .5, np.full(len(q), m)))
    return [np.concatenate(z) for z in zip(*out)]
if __name__ == "__main__":
    L = load5(); X, s, w, m = dev_rows(L); y = L["y"][s]; print("rows", len(X), "mid", int(m.sum())); print({CL[c]: (int((y == c).sum()), int(((y == c) & (m == 1)).sum()), len(set(L["id"][s[(y == c) & (m == 1)]]))) for c in range(5)})
