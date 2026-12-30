from common9 import *; import common9 as C
mode = sys.argv[2]; y0 = y.copy(); C.setup(mode); y, use = C.y, C.use; Z = np.load(H / "data/pi_rows.npz", allow_pickle=True); sc = .15 * tw[3] / Z["w"].sum(); PP = np.full((len(y), 5), np.nan, "f4"); k5, T5, V5 = live("data/live/rows5.csv"); V5[V5[:, 187] == -1] = V5[V5[:, 187] == -1]; Q5 = []; mt = np.array(["192.168.1.125|56509|74.125.250.243|3478" in q for q in k5]); MT = (V5[mt], np.full(mt.sum(), 4), 10 / np.sqrt(cnt(k5[mt]))); B1 = np.array([[0, 0, .5, 0, .5], [0, 1.25, 0, 0, 0]])
for a, b in GroupKFold(4).split(y, groups=L["app"]):
    s = set(L["app"][b]); m = C.fit9(a[use[a]], np.array([q not in s for q in aapp]), np.array([q not in s for q in gapp]), negs(["data/live/rows1.csv"]) + [(Z["X"], Z["y"], Z["w"] * sc), MT]); PP[b] = m.predict_proba(X[b]); Q5.append(m.predict_proba(V5)); print("fold", flush=True)
np.savez(H / f"data/cv12_{mode}.npz", P=PP, Q5=np.array(Q5), k5=k5, T5=T5, b5=np.expm1(V5[:, 7]) + np.expm1(V5[:, 9]), isg=isg, y0=y0)

old = np.load(H / f"data/cv11_{mode}.npz", allow_pickle=True)["P"]; last = np.zeros(len(y), bool); last[L["last"]] = True; ok = last & (y0 >= 0) & (L["now"] >= 3000) & ~isg & (L["tot"] >= 1e5) & (L["src"] == "fil")
for nm, Q in (("before", old), ("with the Meet call", PP)):
    p = (np.log(Q + 1e-9) + B1[(L["T"] >= 1.5).astype(int)]).argmax(1); print(nm, {CL[c]: round(float(np.mean(p[ok & (y0 == c)] == c)), 3) for c in range(5)}, "RTVideo called Voice", round(float(np.mean(p[ok & (y0 == 2)] == 4)), 3))
