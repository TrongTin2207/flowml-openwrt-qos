#!/usr/bin/env python3
"""mk_flows.py [N_PER_LABEL] -- builds exp2_hybrid/flows.json: recorded flows of the 5 labels to replay through the board.
Source: data/fil_relabeling (flows_def.csv: final label of every flow; packets/<capture>.csv: its packets).
Per flow the first 40 packets from the first packet the client sent: [seconds since that packet, IP length, 1 = client -> server].
Only flows whose first 32 packets arrive within 3 s are taken, so a run of a few tens of seconds sees them all classified.
These flows are part of the data the models were trained on: the experiment measures cost and delay, it is not an accuracy test."""
import sys, json, pandas as pd, numpy as np
N = int(sys.argv[1]) if len(sys.argv) > 1 else 150; D = "/home/user/vnpt/data/fil_relabeling"; out = []
d = pd.read_csv(f"{D}/flows_def.csv", low_memory=False, usecols=["key", "fk", "transport", "pkts", "bytes", "final_label"]); d = d[(d.pkts >= 60) & d.final_label.isin(["Other", "Game", "RTVideo", "VStream", "Voice"])]
cand = pd.concat([g.sample(min(len(g), 6 * N), random_state=7) for _, g in d.groupby("final_label")]); got = {c: 0 for c in d.final_label.unique()}
for key, g in sorted(cand.groupby("key"), key=lambda kv: -len(kv[1])):
    if all(got[c] >= N for c in g.final_label.unique()): continue
    try: p = pd.read_csv(f"{D}/packets/{key}.csv", usecols=["Time", "Length Wire", "Dir", "flow_id"], dtype={"flow_id": str})
    except Exception as e: print("skip", key, e); continue
    p = p[p.flow_id.isin(set(g.fk))].sort_values("Time", kind="stable")
    for r in g.itertuples():
        if got[r.final_label] >= N: continue
        q = p[p.flow_id == r.fk]; up = np.flatnonzero(q.Dir.values == 1)
        if not len(up): continue
        q = q.iloc[up[0]:up[0] + 40]
        if len(q) < 40 or q.Time.iloc[31] - q.Time.iloc[0] > 3: continue
        t = (q.Time - q.Time.iloc[0]).round(5); out.append(dict(label=r.final_label, key=key, fk=r.fk, pk=[[float(a), int(min(max(b - 14, 32), 1500)), int(c)] for a, b, c in zip(t, q["Length Wire"], q.Dir)])); got[r.final_label] += 1
print(got, len(out)); json.dump(out, open(__file__.rsplit("/", 1)[0] + "/flows.json", "w"))
