#!/usr/bin/env python3
"""Compare the flowml integer policy code (same source as flowml_policy.ko) with sklearn on seq_N_v2 test.

  verify_kernel_vs_sklearn.py MODEL.pkl MODEL.blob [--from-board preds.bin]
"""
import sys, os, json, pickle, struct, subprocess, tempfile, types
import numpy as np, pandas as pd
from scipy.stats import skew as sp_skew, kurtosis as sp_kurt
from sklearn.metrics import f1_score
R = "/home/user/vnpt"; HERE = os.path.dirname(os.path.abspath(__file__))
pkl, blob = sys.argv[1], sys.argv[2]
meta = json.load(open(pkl.replace(".pkl", ".json"))); N = int(meta["N"]); classes = np.array(meta["classes"])
src = open(f"{R}/experiments/base/model/sweep_tree_models.py").read()
g = {"np": np, "sp_skew": sp_skew, "sp_kurt": sp_kurt}
i0 = src.index("def extract_features"); i1 = src.find("\ndef ", i0 + 10)
exec(src[i0:i1 if i1 > 0 else len(src)], g)
df = pd.read_csv(f"{R}/{meta['dataset']}/test.csv")
L = df[[f"len_{i}" for i in range(1, N + 1)]].values.astype(np.int64)
I = np.rint(df[[f"iat_{i}" for i in range(1, N + 1)]].values * 1e6).astype(np.int64)
D = df[[f"dir_{i}" for i in range(1, N + 1)]].values.astype(np.int64)
size_off = struct.unpack_from("<h", open(blob, "rb").read(48), 14)[0]
rec = ((D & 1) << 31) | (np.clip(L - size_off, 0, 0x7ff) << 20) | np.clip(I, 0, 0xfffff)
tmp = tempfile.mkdtemp(); rec.astype("<u4").tofile(f"{tmp}/rings.bin")
exe = f"{tmp}/flowml_host"
subprocess.run(["gcc", "-O2", "-Wall", "-o", exe, f"{HERE}/flowml_host.c"], check=True)
subprocess.run([exe, blob, f"{tmp}/rings.bin", f"{tmp}/out.bin"], check=True)
nf = len(meta["features"])
out = np.fromfile(f"{tmp}/out.bin", dtype=np.dtype([("cls", "u1"), ("conf", "u1"), ("_", "V6"), ("feat", "<i8", nf)]))
X = g["extract_features"](df, N)
m = pickle.load(open(pkl, "rb")); m = m.get("model", m) if isinstance(m, dict) else m
pp = m.predict_proba(X); ps = pp.argmax(1); pc = out["cls"].astype(int)
scale = np.array([1e6 if (n.startswith("iat_") and not n.endswith(("skew", "kurt"))) or n == "duration" else 1 for n in meta["features"]])
F = out["feat"] / 4294967296.0 / scale
err = np.abs(F - X) / (np.abs(X) + 1e-6)
sat = (I.max(1) >= 0xfffff) | ((L - size_off).max(1) > 0x7ff)
print(f"windows {len(df)}  (saturated IAT/size in {sat.sum()})")
print("feature rel err p99.9 / max (non-saturated windows):")
for i, n in enumerate(meta["features"]):
    e = err[~sat, i]; print(f"  {n:16s} {np.quantile(e, 0.999):.2e} {e.max():.2e}")
agree = (pc == ps).mean()
print(f"prediction agreement kernel-code vs sklearn: {agree:.5f} ({(pc != ps).sum()} differ)")
y = df.category.values
print("macro-F1 sklearn %.4f  kernel-code %.4f" % (f1_score(y, classes[ps], average="macro"), f1_score(y, classes[pc], average="macro")))
conf_sk = (pp.max(1) * 255).astype(int)
print("confidence |kernel - sklearn| mean %.2f max %d (0..255)" % (np.abs(out["conf"].astype(int) - conf_sk).mean(), np.abs(out["conf"].astype(int) - conf_sk).max()))
if os.environ.get("DBG"):
    np.set_printoptions(linewidth=200, suppress=True)
    for name in os.environ["DBG"].split(","):
        i = meta["features"].index(name); e = err[:, i].copy(); e[sat] = 0; w = np.argsort(-e)[:3]
        for k in w:
            print(name, "win", k, "kernel", F[k, i], "ref", X[k, i], "\n  len", L[k], "\n  dir", D[k], "\n  iat", I[k])
    sub = (pc != ps) & ~sat; print("differ among non-saturated:", sub.sum(), "of", (~sat).sum())
    # which feature decides: flip analysis by replacing kernel feats one at a time into X
    Xk = (F).astype(np.float32)
    print("agreement using kernel feats in sklearn:", (m.predict(Xk) == classes[ps]).mean() if hasattr(m, "classes_") and m.classes_.dtype.kind in "US" else (m.predict_proba(Xk).argmax(1) == ps).mean())
    for i, n in enumerate(meta["features"]):
        X2 = X.copy(); X2[:, i] = Xk[:, i]; print(f"  only {n:16s} from kernel: {(m.predict_proba(X2).argmax(1) == ps).mean():.5f}")
sys.exit(0 if agree >= 0.99 else 1)
