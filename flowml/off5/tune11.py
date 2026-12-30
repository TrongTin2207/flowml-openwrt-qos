from data5 import *
L = load5(); last = np.zeros(len(L["y"]), bool); last[L["last"]] = True; T = L["T"]; tot = L["tot"]; src = L["src"]
BS = {"deployed": [[0, .5, 1.5, 0, 1.75], [0, 1.75, 0, 0, 0]], "none": [[0] * 5, [0] * 5], "game .75": [[0, 0, 0, 0, 0], [0, .75, 0, 0, 0]], "game 1.25": [[0, 0, .5, 0, .5], [0, 1.25, 0, 0, 0]]}
for mode in ("game", "drop"):
    z = np.load(H / f"data/cv11_{mode}.npz", allow_pickle=True); P, Q, k5, T5, b5, isg, y = (z[k] for k in ("P", "Q5", "k5", "T5", "b5", "isg", "y0")); ok = (y >= 0) & (L["now"] >= 3000) & ~isg & ~np.isnan(P[:, 0]); print("=====", mode)
    for nm, B in BS.items():
        B = np.array(B); f = lambda p, t: (np.log(p + 1e-9) + B[(t >= 1.5).astype(int)]).argmax(-1); p = f(P, T); big = ok & last & (tot >= 1e5); sm = ok & (tot < 2e4) & (y == 0)
        print(nm, "fil last", {CL[c]: round(float(np.mean(p[big & (src == "fil") & (y == c)] == c)), 2) for c in range(5)}, "live", {CL[c]: round(float(np.mean(p[big & (src == "live") & (y == c)] == c)), 3) for c in (0, 3)}, "| 0-1.5 s", {CL[c]: round(float(np.mean(p[ok & (tot >= 2e4) & (T < 1.5) & (y == c)] == c)), 2) for c in range(5)}, "| small Other flows called", {CL[c]: round(float(np.mean(p[sm] == c)), 4) for c in (1, 2, 4)})
        q = np.array([f(Q[j], T5) for j in range(4)]); g = lambda s: {CL[c]: round(float(np.mean(q[:, s] == c)), 2) for c in range(5) if (q[:, s] == c).any()}
        me = np.array([a.startswith("UDP|192.168.1.125") and "74.125.250.243|3478" in a for a in k5]); tu = np.array(["41641|192.168.101.218" in a for a in k5]); sm5 = np.array([a.startswith("TCP|192.168.1.125") and a.split("|")[4] == "443" for a in k5]) & (b5 < 1e5); print("      Meet", me.sum(), g(me), "| tunnel", g(tu), "| PC small TCP", sm5.sum(), g(sm5))
