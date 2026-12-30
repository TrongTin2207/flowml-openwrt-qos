"""table for the kernel model: one row per flow = 33 integer features of its first packets (k32host), label, weight, app"""
from common9 import *; import common9 as C, io
def k32(txt):
    c = H / f"data/k32_{Path(txt).stem}.npz"
    if c.exists() and c.stat().st_mtime > max(os.path.getmtime(txt), os.path.getmtime(H / "k32host")): z = np.load(c, allow_pickle=True); return z["id"], z["K"]
    o = subprocess.run([H / "k32host"], stdin=open(txt), capture_output=True, check=True, text=True).stdout.splitlines(); i = np.array([l.split(",", 1)[0] for l in o], object); K = np.array([np.fromstring(l.split(",", 1)[1], sep=",") for l in o]); np.savez(c, id=i, K=K); return i, K
def ktable():
    la = L["last"]; fi = {L["id"][j]: j for j in la}; first = {}
    for j in range(len(y) - 1, -1, -1): first[L["id"][j]] = j          # first row of each flow = the first look of the XGBoost model
    R = []
    for nm, p in [(b, D / f"live/off/{b}.txt") for b, _, _ in LIVE] + [("fil", H / "data/fil.txt")]:
        for kind, q in (("real", p), ("dev", H / f"data/dev_{nm}_0.txt")):
            i, K = k32(q); k = np.array([z in fi for z in i]); j = np.array([fi[z] for z in i[k]]); R.append(pd.DataFrame(dict(id=i[k], kind=kind, j=j, y=C.y[j], app=L["app"][j], base=L["base"][j], tot=L["tot"][j], src=L["src"][j], use=C.use[j] | (L["now"][j] < 3000) & False, first=[first[z] for z in i[k]], K=list(K[k]))))
    i, K = k32(H / "data/aug.txt"); A = pd.read_csv(H / "data/aug_ids.tsv", sep="\t", header=None, names=["id", "key"]).drop_duplicates("id").set_index("id").key; k = np.array([z in A.index for z in i]); R.append(pd.DataFrame(dict(id=i[k], kind="aug", j=-1, y=1, app=["fil:" + man[q] for q in A.loc[i[k]]], base=["fil:" + q for q in A.loc[i[k]]], tot=1e6, src="aug", use=True, first=-1, K=list(K[k]))))
    T = pd.concat(R, ignore_index=True); T = T[(T.y >= 0) & (T.tot >= 3000)].reset_index(drop=True); w = np.where(T.tot >= 1e5, 1., .4) * np.where(T.kind == "real", 1., .5); n = T.groupby("y").apply(lambda d: w[d.index].sum()); 
    for c in (1, 2, 4): w[T.y == c] *= max(1, .35 * n[3] / n[c])
    w[T.y == 3] *= 2; T["w"] = w; return T
if __name__ == "__main__": T = ktable(); print(len(T), T.groupby(["kind", "y"]).size().unstack().to_string()); K = np.stack(T.K); print("n packets", pd.Series(K[:, 17]).value_counts().head(4).to_dict())
