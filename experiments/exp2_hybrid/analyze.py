#!/usr/bin/env python3
"""analyze.py RUN_DIR... -- experiment 2: one row per run (results/exp2/NAME), markdown table on stdout, summary.json per run.
Only the replayed flows count (pi42 -> lab server, port 40500); their truth is client.csv.
  kernel %            share of first labels given by the kernel model alone (the rest went to the daemon)
  label after ms      age of the flow (since its first packet) when the first label came, p50 / p95 -- mostly waiting for 32 packets
  decide us           from "32 packets are there" to the label: queue + kernel model (+ round trip to the daemon), p50 / p95 / p99
  first right %       first label = truth
  right after ms      age of the flow at the first label that equals the truth, p50 / p95; "ever %" = share of flows that got it
  CPU %               board busy over the seconds of the load, all 4 cores = 100; "idle" = the 4 s before the load
  daemon %            CPU of flowml-off, 100 = one core"""
import sys, json, csv, os, re, collections
def pct(x, p): x = sorted(x); return x[min(len(x) - 1, int(p * len(x)))] if x else None
def samp(path):
    S = []; start = None; cur = None
    for l in open(path, errors="replace"):
        if l.startswith("#START"): _, e, u = l.split(); start = float(e) - float(u)
        elif l.startswith("#T "): cur = dict(t=start + float(l[3:]), cpu=None, off=None, cnt={}); S.append(cur)
        elif cur is None: continue
        elif l.startswith("cpu "): cur["cpu"] = [int(x) for x in l.split()[1:8]]
        elif l.startswith("#P ") and "(flowml-off)" in l: w = l.split(); cur["off"] = int(w[14]) + int(w[15])
        else:
            m = re.match(r"\s+(\w+)\s+(\d+)$", l)
            if m: cur["cnt"][m[1]] = int(m[2])
    return [s for s in S if s["cpu"]]
def busy(a, b): t = sum(b["cpu"]) - sum(a["cpu"]); d = [y - x for x, y in zip(a["cpu"], b["cpu"])]; return dict(busy=100 * (t - d[3] - d[4]) / t, usr=100 * d[0] / t, sys=100 * d[2] / t, softirq=100 * (d[5] + d[6]) / t)
def run(d):
    meta = dict(x.split("=", 1) for x in open(f"{d}/meta.txt").read().split() if "=" in x); R = dict(name=os.path.basename(d.rstrip("/")), fps=float(meta["fps"]), conf=int(meta["conf"]))
    D = {}; T = {}; ts = []; inet = meta.get("gen") == "inet"     # inet: real flows to public sites (run_inet.sh), matched by source port and destination address
    for r in csv.DictReader(l for l in open(f"{d}/client.csv") if not l.startswith("#")):
        k = r["sport"] + ">" + r["dst"] + ":443" if inet else r["sport"]; ts.append(float(r["t_start"]))
        if inet and r["sport"] == "0": R["no_conn"] = R.get("no_conn", 0) + 1; continue     # the connection never came up: no flow to label
        T[k] = r["label"]
    E = collections.defaultdict(list); R["complete"] = sum(1 for l in open(f"{d}/client.csv") if l.rstrip().endswith(",") and l[0].isdigit()) if inet else None
    for l in open(f"{d}/events.jsonl", errors="replace"):
        try: e = json.loads(l)
        except Exception: continue
        f = e["flow"]
        k = f["src"].split(":")[-1] + ">" + f["dst"] if inet else f["src"].split(":")[-1]
        if e["event"] == "CLASSIFIED" and k in T and (inet or f["dst"].endswith(":40500")) and f["cls"] not in ("-", "?", ""): E[k].append(f)
    n = len(T); first = [v[0] for v in E.values()]; R["flows"] = n; R["labelled_pct"] = 100 * len(first) / n if n else 0.0     # n = 0: a run with an application only (run_inet.sh APP=, 0 flows/s)
    R["kernel_pct"] = 100 * sum(f["source"] == "kernel" for f in first) / max(len(first), 1); R["src"] = dict(collections.Counter(f["source"] for f in first))
    R["label_ms"] = [pct([f["age_ms"] for f in first], p) for p in (.5, .95)]
    R["decide_us"] = [pct([f["queue_us"] + f["infer_us"] + f["user_us"] for f in first], p) for p in (.5, .95, .99)]
    R["user_us"] = [pct([f["user_us"] for f in first if f["source"] == "user"], p) for p in (.5, .99)]
    ok = [T[s] == v[0]["cls"] for s, v in E.items()]; R["first_right_pct"] = 100 * sum(ok) / max(len(ok), 1)
    for src in ("kernel", "user"):
        x = [T[s] == v[0]["cls"] for s, v in E.items() if v[0]["source"] == src]; R[f"first_right_{src}_pct"] = 100 * sum(x) / len(x) if x else None
    rt = [next((f["age_ms"] for f in v if f["cls"] == T[s]), None) for s, v in E.items()]; rt = [x for x in rt if x is not None]
    R["right_ms"] = [pct(rt, p) for p in (.5, .95)]; R["ever_right_pct"] = 100 * len(rt) / n if n else 0.0
    L = collections.defaultdict(lambda: [0, 0])
    for s, v in E.items(): L[T[s]][0] += 1; L[T[s]][1] += T[s] == v[0]["cls"]
    R["by_label_first_right"] = {k: f"{b}/{a}" for k, (a, b) in sorted(L.items())}
    off = float(meta["clock_pi"]) - float(meta["clock_board"]); S = samp(f"{d}/board.samp")
    t0, t1 = (min(ts) - off, max(ts) - off + 3) if ts else (S[0]["t"] + 5, S[-1]["t"] - 12)     # no generator flows: the time the application ran (run_inet.sh waits 5 s before, 12 s after)
    W = [s for s in S if t0 <= s["t"] <= t1]; I = [s for s in S if t0 - 4.5 <= s["t"] <= t0 - .5]
    if len(W) > 1:
        R["cpu"] = busy(W[0], W[-1]); R["cpu_idle_before"] = busy(I[0], I[-1])["busy"] if len(I) > 1 else None
        R["daemon_pct"] = (W[-1]["off"] - W[0]["off"]) / (W[-1]["t"] - W[0]["t"]) if W[0]["off"] is not None and W[-1]["off"] is not None else None
        C = [s for s in S if "infer" in s["cnt"]]                                     # the last snapshot can be cut short
        R["counters"] = {k: C[-1]["cnt"].get(k, 0) - C[0]["cnt"].get(k, 0) for k in ("infer", "fallback_req", "fallback_ok", "fallback_timeout", "fallback_overflow", "event_drop", "relabel", "pkts_captured")}
    m = re.search(r"mean (\d+) us, max (\d+) us.*rss (\d+) kB", open(f"{d}/off.err").read()); R["daemon_decision_us"] = int(m[1]) if m else None; R["daemon_rss_kb"] = int(m[3]) if m else None
    json.dump(R, open(f"{d}/summary.json", "w"), indent=1); return R
RS = sorted((run(d) for d in sys.argv[1:]), key=lambda r: (r["fps"], r["conf"])); f = lambda x, n=0: "-" if x is None else f"{x:.{n}f}"
H = ["run", "flows/s", "conf_thresh", "flows", "labelled %", "kernel %", "label after ms p50 / p95", "decide us p50 / p95 / p99", "daemon round trip us p50 / p99", "first right %", "right after ms p50 / p95", "ever right %", "CPU % (idle before)", "sys + softirq %", "daemon %", "fallback timeouts", "events lost"]
print("| " + " | ".join(H) + " |"); print("|" + "---|" * len(H))
for r in RS:
    c = r.get("cpu"); k = r.get("counters", {})
    print("| " + " | ".join([r["name"], f(r["fps"]), str(r["conf"]), str(r["flows"]), f(r["labelled_pct"], 1), f(r["kernel_pct"], 1), f"{f(r['label_ms'][0])} / {f(r['label_ms'][1])}", " / ".join(f(x) for x in r["decide_us"]),
        " / ".join(f(x) for x in r["user_us"]), f(r["first_right_pct"], 1), f"{f(r['right_ms'][0])} / {f(r['right_ms'][1])}", f(r["ever_right_pct"], 1),
        f"{f(c['busy'], 1)} ({f(r.get('cpu_idle_before'), 1)})" if c else "-", f(c["sys"] + c["softirq"], 1) if c else "-", f(r.get("daemon_pct"), 1), str(k.get("fallback_timeout", "-")), str(k.get("event_drop", "-"))]) + " |")
