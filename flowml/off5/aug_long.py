"""long versions (60-600 s) of recorded downloads and videos: the first syncs as recorded, then blocks of their own later syncs at a scaled rate. Both classes, so age itself says nothing. up to 4 flows share a client."""
from data5 import *
rng = np.random.default_rng(11); L = load5(); y, la = L["y"], L["last"]; info = {L["id"][i]: (y[i], L["tot"][i], L["app"][i], L["base"][i]) for i in la if y[i] in (0, 3)}; DL, VS = [], []
for fn in [D / f"live/off/{b}.txt" for b, _, _ in LIVE] + [H / "data/fil.txt"]:
    for l in open(fn):
        a = l.rstrip("\n").split("|")
        if len(a) < 8 or len(a[6].split()) < 32: continue
        i = f"{a[0]}|{a[1]}|{a[2]}|{a[3]}|{a[5]}"; f = info.get(i)
        if not f or f[1] < 5e6: continue
        t = np.array([[float(x) for x in q.split(",")] for q in a[7].split()]); g = np.zeros((int(t[-1, 0] / 1.055) + 2, 4)); d = np.diff(np.vstack([np.zeros(5), t]), axis=0)
        for k, r in zip((t[:, 0] / 1.055).astype(int), d): g[k] += r[1:]
        if len(g) < 12 or (g < 0).any(): continue
        idle = np.mean(g[3:-1, 3] < 2e4)
        if f[0] == 0 and idle < .15: DL.append((a, g, f))
        if f[0] == 3 and len(g) >= 22: VS.append((a, g, f))
print("download seeds", len(DL), "video seeds", len(VS)); out, ids, S, base, n = [], [], [], 5e8, 0; jobs = [(0, DL[i % len(DL)]) for i in range(500)] + [(3, VS[i % len(VS)]) for i in range(500)]; rng.shuffle(jobs)
while jobs:
    grp = [jobs.pop() for _ in range(min(int(rng.integers(1, 5)), len(jobs)))]; n += 1; cip = f"10.{20 + n // 62500}.{n // 250 % 250}.{n % 250 + 1}"; e = 0
    for c, (a, g, f) in grp:
        N = int(rng.uniform(57, 570)); sc = np.exp(rng.uniform(np.log(.3), np.log(6))) if c == 0 else rng.uniform(.5, 1.6); h = min(8, len(g) // 2); body = g[h:-1]; q = [g[:h] * sc]; m = h
        while m < N: k = int(rng.integers(0, max(1, len(body) - 8))); z = body[k:k + (8 if c == 0 else 24)] * sc; q.append(z); m += len(z)
        v = np.cumsum(np.vstack(q)[:N], 0); v = v[v.sum(1) < 4e9]; off = int(rng.integers(0, 60)) if len(grp) > 1 else 0; ph = rng.uniform(.05, 1); T0 = base + off * 1.055 + ph; r = []; last = None
        for j, b in enumerate(v.astype("i8")):
            if last is None or (b != last).any(): r.append(f"{(j + 1) * 1.055 - ph:.3f}," + ",".join(map(str, b))); last = b
        cp = int(rng.integers(1025, 65000)); out.append(f"{a[0]}|{a[1]}|{a[2]}|{cp}|{cip}|{T0:.3f}|{a[6]}|{' '.join(r)}|0\n"); ids.append((f"{a[0]}|{a[1]}|{a[2]}|{cp}|{T0:.3f}", c, f[2])); e = max(e, off + len(v) + 45)
    S.append(base + np.arange(e) * 1.055); base += e * 1.055 + 30
(H / "data/long.txt").write_text("SYNC " + " ".join(f"{x:.3f}" for x in np.concatenate(S)) + "\n" + "".join(out)); pd.DataFrame(ids).to_csv(H / "data/long_ids.tsv", sep="\t", header=False, index=False)
i, T, tot, now, X = rows(H / "data/long.txt", "long"); print("rows", len(i), "max age", T.max(), "MB", tot.max() / 1e6)
