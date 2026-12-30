"""data/fil_relabeling (cache of model_optimization) -> offreplay input: first 32 wire packets + counters at PPE syncs every 1.055 s. IP lengths. ids.tsv: id, key, fk, label"""
import sys, numpy as np; sys.path.insert(0, "/home/user/vnpt/experiments/model_optimization/code")
from lib import *
m, z = load(); rng = np.random.default_rng(1); fine = z["fine"].astype("f8"); sec, off = z["sec"].astype("f8"), z["sec_off"]; PL, PI, PD = z["plen"], z["piat"], z["pdir"]
fine[..., 1] -= 14 * fine[..., 0]; fine[..., 3] -= 14 * fine[..., 2]; sec[:, 1] -= 14 * sec[:, 0]; sec[:, 3] -= 14 * sec[:, 2]
PER = 1.055; keys = sorted(m.key.unique()); ki = {k: i for i, k in enumerate(keys)}; start = {}; S = {}; base = 1000.; allS = []
for k in keys:
    g = m[m.key == k]; e = float((g.t0 + g.dur).max()); start[k] = base; s = base + rng.random() * PER + np.arange(0, int((e + 45) / PER)) * PER; S[k] = s; allS.append(s); base += e + 60
out = open("data/fil.txt", "w"); ids = open("data/fil_ids.tsv", "w"); out.write("SYNC " + " ".join(f"{x:.3f}" for x in np.concatenate(allS)) + "\n"); n = 0
for i, (key, fk, t0, pr, dur) in enumerate(zip(m.key, m.fk, m.t0, m.transport, m.dur)):
    if pr not in ("TCP", "UDP"): continue
    p = fk.split("|"); rp = int(p[2])
    if rp in (53, 853, 5353, 5355) or ":" in p[1]: continue
    a = ki[key]; cip = f"10.1.{a // 250}.{a % 250 + 1}"; T0 = start[key] + t0; k = int((PD[i][:32] >= 0).sum()); dt = np.cumsum(PI[i][:32].astype("f8"))
    pk = " ".join(f"{int(dt[j] * 1e6)},{int(PL[i][j]) - 14},{int(PD[i][j] == 1)}" for j in range(k))
    c = np.cumsum(fine[i], 0); s = np.cumsum(sec[off[i]:off[i + 1]], 0); ns = len(s); tk = []; last = None
    for x in S[key][np.searchsorted(S[key], T0):]:
        t = x - T0 - .06                                   # ECM -> conntrack delay
        if t < 0: continue
        if t <= 60: v = c[min(int(t * 10), 600) - 1] if t >= .1 else np.zeros(4)
        else: f = t - int(t); hi = s[min(int(t), ns - 1)]; lo = s[min(int(t) - 1, ns - 1)]; v = lo + f * (hi - lo)
        v = v.astype("i8")
        if v.sum() and (last is None or (v != last).any()): tk.append(f"{x - T0:.3f},{v[0]},{v[1]},{v[2]},{v[3]}"); last = v
        if t > dur + 2 or t > 650: break
    if not tk: continue
    out.write(f"{pr}|{p[1]}|{rp}|{p[3]}|{cip}|{T0:.3f}|{pk}|{' '.join(tk)}|0\n"); ids.write(f"{pr}|{p[1]}|{rp}|{p[3]}|{T0:.3f}\t{key}\t{fk}\t{m.final_label[i]}\n"); n += 1
print("flows", n, "syncs", sum(map(len, allS)))
