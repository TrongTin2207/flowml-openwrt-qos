"""5-class rows: fil_relabeling (simulated offload) + live board sessions (VStream / Other). groups: base = capture file / page, app = application / service"""
import sys, os; os.environ.setdefault("OMP_NUM_THREADS", "8"); sys.path.insert(0, "/home/user/vnpt/experiments/board_classifier/train")
import off_data as od; from off_data import *
H = Path("/home/user/vnpt/experiments/flowml-kmod/off5"); CL = ["Other", "Game", "RTVideo", "VStream", "Voice"]
def rows(txt, name):
    c = H / f"data/{name}.npz"
    if c.exists() and c.stat().st_mtime > max(os.path.getmtime(txt), os.path.getmtime(H / "offreplay")): z = np.load(c, allow_pickle=True); return [z[k] for k in ("id", "T", "tot", "now", "X")]
    p = subprocess.run([H / "offreplay"], stdin=open(txt), capture_output=True, check=True, text=True).stdout.splitlines(); s = [l.split(",", 4) for l in p]
    a = [np.array([x[0] for x in s]), *[np.array([x[j] for x in s], "f8") for j in (1, 2, 3)], np.array([np.fromstring(x[4], sep=",", dtype="f4") for x in s])]; np.savez(c, id=a[0], T=a[1], tot=a[2], now=a[3], X=a[4]); return a
od.orows = lambda b, old: rows(D / f"live/off/{b}.txt", "live_" + b)
LIVE = [(b, o, True) for b, o in OLD.items()] + [("o1", "outo1", False), ("o2", "outo1", False), ("o4", "outt4", False), ("i1", "outi", False)]
def load5():
    L = oload(LIVE); y = np.where(L["y"] == 1, 3, np.where(L["y"] == 0, 0, -1))
    A = dict(id=L["id"], T=L["T"], tot=L["tot"], now=L["now"], X=L["X"], y=y, w=L["w"], base=np.array(["live:" + s for s in L["base"]], object), app=np.array(["live:" + s for s in L["svc"]], object), src=np.full(len(y), "live", object))
    id_, T, tot, now, X = rows(H / "data/fil.txt", "fil"); I = pd.read_csv(H / "data/fil_ids.tsv", sep="\t", header=None, names=["id", "key", "fk", "lab"]).drop_duplicates("id").set_index("id").loc[id_]
    man = pd.read_csv("/home/user/vnpt/data/fil_relabeling/manifest.csv", usecols=["key", "app"]).set_index("key").app; yy = I.lab.map({c: i for i, c in enumerate(CL)}).to_numpy(); c = I.groupby(level=0).lab.transform("size").to_numpy()
    w = np.where(tot >= 1e5, 1., .3) / np.sqrt(c) * np.where(yy == 3, 2., 1.)
    B = dict(id=id_, T=T, tot=tot, now=now, X=X, y=yy, w=w, base=("fil:" + I.key).to_numpy(object), app=np.array(["fil:" + str(man.get(k, k)) for k in I.key], object), src=np.full(len(yy), "fil", object))
    R_ = {k: np.concatenate([A[k], B[k]]) for k in A}; u = {}; [u.__setitem__(s, i) for i, s in enumerate(R_["id"])]; R_["last"] = np.array(list(u.values())); return R_
def tunnels():
    """Tailscale tunnels seen on the board (no truth file, label Other)"""
    r = []
    for b, _, _ in LIVE:
        id_, T, tot, now, X = rows(D / f"live/off/{b}.txt", "live_" + b); k = np.array(["|41641" in i.rsplit("|", 1)[0] for i in id_]) & (tot >= 15000); c = pd.Series(id_[k]); r.append((X[k], 3 / np.sqrt(c.groupby(c).transform("size").to_numpy()), np.full(k.sum(), b, object)))
    return [np.concatenate(z) for z in zip(*r)]
