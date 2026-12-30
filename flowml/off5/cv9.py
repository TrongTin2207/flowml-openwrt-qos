from common9 import *; import common9 as C
mode = sys.argv[2]; y0 = y.copy(); C.setup(mode); y, use = C.y, C.use; print("== mode", mode, "game-service flows relabelled:", len(cand), pd.Series([i.split("|")[0] for i in cand]).value_counts().to_dict(), flush=True)
k2, T2, V2 = live("data/live/rows3.csv"); V2[:, 187:220] = -1; tests = (("ubuntu", "192.168.1.125|1254|91.189.91.107", 0), ("tunnel", "41641|192.168.101.218", 0), ("game207", "43.169.21.10", 1))
P = np.full(len(y), -1); DP = np.full(len(ds), -1); hits = {t[0]: [] for t in tests}; lg = {0: [], 3: []}; gm = []; AB = [(0, 1.5), (1.5, 5), (5, 15), (15, 60), (60, 1e9)]
for a, b in GroupKFold(4).split(y, groups=L["app"]):
    s = set(L["app"][b]); tr = a[use[a]]; te = b; ta = np.array([q not in s for q in aapp]); tg = np.array([q not in s for q in gapp]); m = C.fit9(tr, ta, tg, negs(["data/live/rows1.csv"])); P[te] = pr(m, X[te], L["T"][te])
    inb = np.zeros(len(y), bool); inb[b] = True; z = inb[ds]; DP[z] = pr(m, DX[z], DX[z, 0])
    for t, p, c in tests: z = np.array([p in q for q in k2]); hits[t].append(round(float(np.mean(pr(m, V2[z], T2[z]) == c)), 2))
    for c in (0, 3): z = ~tg & (gy == c); lg[c].append(pr(m, GX[z], np.full(z.sum(), 99.)) == c)
    z = ~ta; gm.append(pr(m, AX[z], np.full(z.sum(), 99.)) == 1)
last = np.zeros(len(y), bool); last[L["last"]] = True; ok = (y0 >= 0) & (L["now"] >= 3000) & (L["tot"] >= 2e4) & ~isg; big = ok & last & (L["tot"] >= 1e5)
for z in ("fil", "live"): print("  last", z, {CL[c]: f"{np.mean(P[big & (L['src'] == z) & (y0 == c)] == c):.3f}" for c in range(5) if (big & (L['src'] == z) & (y0 == c)).any()}, "Other called Game", round(float(np.mean(P[big & (L['src'] == z) & (y0 == 0)] == 1)), 4))
print("  by age", {f"{lo}-{hi:g}s": {CL[c]: round(float(np.mean(P[ok & (y0 == c) & (L["T"] >= lo) & (L["T"] < hi)] == c)), 2) for c in range(5)} for lo, hi in AB})
for mm in (0, 1): print("  ", "mid-flow" if mm else "other device", {CL[c]: round(float(np.mean(DP[(dm == mm) & (y0[ds] == c) & ~isg[ds]] == c)), 3) for c in range(5)})
print("  game-service flows called Game", round(float(np.mean(P[isg & last] == 1)), 3), "| long", {CL[c]: round(float(np.concatenate(v).mean()), 3) for c, v in lg.items()}, "TCP game", round(float(np.concatenate(gm).mean()), 3), "| right per fold", hits, flush=True)
np.savez(H / f"data/oof9_{mode}.npz", P=P)
