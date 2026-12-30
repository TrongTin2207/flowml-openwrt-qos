import json, pandas as pd, numpy as np
h = pd.read_csv("/home/user/vnpt/experiments/flowml-kmod/off5/data/hold.csv"); o = []
for r in h.itertuples():
    p = pd.read_csv(f"/home/user/vnpt/data/fil_relabeling/packets/{r.key}.csv", usecols=["Time", "Length Wire", "Dir", "flow_id"], dtype={"flow_id": str}); p = p[p.flow_id == r.fk].sort_values("Time", kind="stable"); t = (p.Time - p.Time.iloc[0]).round(5); k = t < 120
    pk = [[a, int(b) - 14, int(c)] for a, b, c in zip(t[k], p["Length Wire"][k], p.Dir[k])]
    f = next(i for i, x in enumerate(pk) if x[2] == 1); pk = [[round(a - pk[f][0], 5), b, c] for a, b, c in pk[f:]]      # the client opens the flow
    o.append(dict(name=f"{r.final_label}|{r.key}", pk=pk)); print(o[-1]["name"], len(pk), "starts with", pk[0], "skipped", f)
json.dump(o, open("/home/user/vnpt/experiments/flowml-kmod/off5/data/replay.json", "w"))
