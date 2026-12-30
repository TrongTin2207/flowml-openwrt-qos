"""capture files kept out of training for the replay through the board: at most 2 files per application and class"""
from data5 import *
d = pd.read_csv("/home/user/vnpt/data/fil_relabeling/flows_def.csv", low_memory=False, usecols=["key", "fk", "transport", "pkts", "bytes", "dur", "final_label"]); man = pd.read_csv("/home/user/vnpt/data/fil_relabeling/manifest.csv", usecols=["key", "app"]).set_index("key").app
d["app"] = d.key.map(man); o = []
for c, n in (("Voice", 6), ("RTVideo", 6), ("Game", 6)):
    e = d[(d.final_label == c) & (d.transport == "UDP") & (d.pkts >= 2000) & (d.dur >= 60)].sample(frac=1, random_state=5); e = e.drop_duplicates("key"); e = e[e.groupby("app").cumcount() < 2].sort_values("app"); e = e.iloc[np.unique(np.linspace(0, len(e) - 1, n).astype(int))]; o.append(e)
o = pd.concat(o); print(o.to_string()); o.to_csv(H / "data/hold.csv", index=False)
