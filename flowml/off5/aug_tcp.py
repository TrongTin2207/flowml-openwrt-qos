"""Game over TCP, made from the recorded UDP game flows: +12 B headers, handshake, delayed ACKs, merged messages, lower rates. Placed in the same capture timeline."""
import numpy as np, pandas as pd
rng = np.random.default_rng(3); I = pd.read_csv("data/fil_ids.tsv", sep="\t", header=None, names=["id", "key", "fk", "lab"]); G = I[I.lab == "Game"].set_index("id"); o = []; ids = []; sync = None
for l in open("data/fil.txt"):
    if l.startswith("SYNC"): sync = l; continue
    a = l.rstrip("\n").split("|"); i = f"{a[0]}|{a[1]}|{a[2]}|{a[3]}|{a[5]}"
    if i not in G.index:
        o.append(l); continue
    o.append(l); pk = np.array([[int(x) for x in p.split(",")] for p in a[6].split()]); tk = np.array([[float(x) for x in t.split(",")] for t in a[7].split()])
    if tk[-1, 1] + tk[-1, 3] < 300: continue
    for v in range(6):
        r = rng.uniform(.15, 1); mg = rng.uniform(1, 1.8); ak = rng.uniform(.1, .8, 2); rtt = rng.uniform(8e3, 8e4); rp = 443 if rng.random() < .12 else int(rng.integers(1024, 60000)); cp = int(rng.integers(20000, 65000))
        P = [(0, 52, 1), (rtt, 52, 0), (rtt + 200, 40, 1)]; t0 = rtt + rng.uniform(300, 3e4); s = 1 / r
        for t, n, u in pk:
            if rng.random() > 1 / mg: continue
            x = t0 + t * s; m = min(int((n - 28) * rng.uniform(1, 2 * mg - 1)) + 40, 1500); P.append((x, m, u))
            if rng.random() < ak[u]: P.append((x + (rtt if u else 0) + rng.uniform(100, 4e4), 40, 1 - u))
        P = sorted(P)[:32]
        d = np.diff(np.vstack([np.zeros(5), tk]), axis=0); pu, bu, pd_, bd = (d[:, j] * r for j in (1, 2, 3, 4)); nu, nd = pu / mg, pd_ / mg; au, ad = nd * ak[0], nu * ak[1]
        q = np.column_stack([nu + au, np.maximum(bu - 28 * pu, 0) + 40 * (nu + au), nd + ad, np.maximum(bd - 28 * pd_, 0) + 40 * (nd + ad)]); q[0] += [2, 92, 1, 52]; c = np.cumsum(q, 0).astype(int)
        if (np.array([p[0] for p in P]) > 60e6).any() or len(P) < 32: continue
        T0 = float(a[5]) + .001 * (v + 1); o.append(f"TCP|{a[1]}|{rp}|{cp}|10.9.{v}.{len(ids) % 250 + 1}|{T0:.3f}|{' '.join(f'{int(x)},{n},{u}' for x, n, u in P)}|{' '.join(f'{t:.3f},' + ','.join(map(str, z)) for t, z in zip(tk[:, 0], c))}|0\n"); ids.append((f"TCP|{a[1]}|{rp}|{cp}|{T0:.3f}", G.loc[i].key if isinstance(G.loc[i].key, str) else G.loc[i].key.iloc[0]))
open("data/aug.txt", "w").write(sync + "".join(o)); pd.DataFrame(ids).to_csv("data/aug_ids.tsv", sep="\t", header=False, index=False); print("synthetic TCP game flows", len(ids))
