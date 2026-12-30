from common9 import *; import common9 as C
mode = sys.argv[2]; y0 = y.copy(); C.setup(mode); y, use = C.y, C.use; Z = np.load(H / "data/pi_rows.npz", allow_pickle=True); sc = .15 * tw[3] / Z["w"].sum(); PP = np.full((len(y), 5), np.nan, "f4"); k5, T5, V5 = live("data/live/rows5.csv"); V5[V5[:, 187] == -1] = V5[V5[:, 187] == -1]; Q5 = []
for a, b in GroupKFold(4).split(y, groups=L["app"]):
    s = set(L["app"][b]); m = C.fit9(a[use[a]], np.array([q not in s for q in aapp]), np.array([q not in s for q in gapp]), negs(["data/live/rows1.csv"]) + [(Z["X"], Z["y"], Z["w"] * sc)]); PP[b] = m.predict_proba(X[b]); Q5.append(m.predict_proba(V5)); print("fold", flush=True)
np.savez(H / f"data/cv11_{mode}.npz", P=PP, Q5=np.array(Q5), k5=k5, T5=T5, b5=np.expm1(V5[:, 7]) + np.expm1(V5[:, 9]), isg=isg, y0=y0)
