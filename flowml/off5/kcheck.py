import numpy as np, subprocess, sys; from pathlib import Path
z = np.load("data/kcheck.npz", allow_pickle=True); want = {i: (c, f) for i, c, f in zip(z["ids"], z["cls"], z["conf"])}; got = {}
for f in sys.argv[1:]:
    for l in subprocess.run(["./k32host", "32", "k5.blob"], stdin=open(f), capture_output=True, text=True).stdout.splitlines(): a = l.split(","); got[a[0]] = (int(a[2]), int(a[3]) / 255)
k = [i for i in want if i in got]; d = np.array([got[i][0] != want[i][0] for i in k]); cd = np.array([abs(got[i][1] - want[i][1]) for i in k]); print("flows", len(k), "class differs", int(d.sum()), "| on those, sklearn top vote", np.round([want[k[j]][1] for j in np.flatnonzero(d)][:8], 3), "| max |vote share diff|", cd.max().round(4))
