"""Dac trung va doc/ghi model DUNG Y HET rf_core.h cua rf_agent (20 dac trung, RFB1)."""
import math, struct
import numpy as np

N = 64
CLASSES = ["Background", "Game", "RTVideo", "VStream", "Voice"]     # thu tu lop cua model cu
FEATURES = [f"len_{s}" for s in ("min", "max", "mean", "std", "p25", "p75", "skew", "kurt")] + \
           [f"iat_{s}" for s in ("min", "max", "mean", "std", "p25", "p75", "skew", "kurt")] + \
           ["fwd_ratio", "fwd_bytes_ratio", "duration", "rate"]
GROUP_CLASS = {"videocall": "RTVideo", "voicecall": "Voice", "game": "Game", "longvideo": "VStream",
               "shortvideo": "VStream", "background": "Background", "download": "Background"}

def _clean(v):
    return float(np.float32(v)) if math.isfinite(v) else 0.0

def _stats8(x):
    n = len(x); s = sorted(x); mean = sum(x) / n
    m2 = m3 = m4 = 0.0
    for v in x:
        d = v - mean; d2 = d * d; m2 += d2; m3 += d2 * d; m4 += d2 * d2
    m2 /= n; m3 /= n; m4 /= n
    lim = (1e-15 * mean) ** 2
    if m2 <= lim: skew = kurt = float("nan")
    else: skew = m3 / m2 ** 1.5; kurt = m4 / (m2 * m2) - 3.0
    def pct(q):
        pos = (n - 1) * q / 100.0; lo = int(math.floor(pos)); hi = lo + 1 if lo + 1 < n else lo
        return s[lo] + (s[hi] - s[lo]) * (pos - lo)
    return [_clean(v) for v in (s[0], s[-1], mean, math.sqrt(m2), pct(25), pct(75), skew, kurt)]

def features(lens, iats, dirs):
    """lens: do dai frame (da +14, da cat 1514, chieu xuong < 60 da nang len 60); iats: giay, iats[0] bo qua;
    dirs: 1 = chieu len. Tra ve list 20 float (gia tri float32)."""
    n = len(lens)
    f = _stats8(lens) + _stats8(iats[1:])
    tot = sum(lens); up = sum(dirs); upb = sum(l for l, d in zip(lens, dirs) if d)
    dur = sum(iats[1:])
    f += [_clean(up / n), _clean(upb / tot if tot > 0 else 0.5), _clean(dur), _clean(n / dur if dur > 0 else 0.0)]
    return f

def board_len(ip_len, up):
    """Nhu board: do dai IP + 14 (l2-add), cat 1514; goi chieu xuong < 60 nang len 60 (min-len-down)."""
    l = min(ip_len + 14, 1514)
    return l if up or l >= 60 else 60

def save_rfb1(model, path):
    with open(path, "wb") as f:
        f.write(b"RFB1"); f.write(struct.pack("<IIII", len(model.estimators_), 20, len(CLASSES), N))
        for c in CLASSES:
            b = c.encode()[:15]; f.write(b + b"\0" * (16 - len(b)))
        for e in model.estimators_:
            t = e.tree_; n = t.node_count
            f.write(struct.pack("<I", n))
            f.write(t.feature.astype("<i4").tobytes()); f.write(t.threshold.astype("<f8").tobytes())
            f.write(t.children_left.astype("<i4").tobytes()); f.write(t.children_right.astype("<i4").tobytes())
            v = t.value[:, 0, :].astype("<f8"); v = v / v.sum(axis=1, keepdims=True)
            f.write(v.tobytes())

class RFB1:
    """Doc va suy luan model RFB1 bang numpy (de cham model cu tren cung tap test)."""
    def __init__(self, path):
        b = open(path, "rb").read(); assert b[:4] == b"RFB1"
        self.nt, self.nf, self.nc, self.n = struct.unpack_from("<IIII", b, 4); o = 20
        self.classes = [b[o + 16 * i:o + 16 * i + 16].split(b"\0")[0].decode() for i in range(self.nc)]; o += 16 * self.nc
        self.trees = []
        for _ in range(self.nt):
            (n,) = struct.unpack_from("<I", b, o); o += 4
            fe = np.frombuffer(b, "<i4", n, o); o += 4 * n
            th = np.frombuffer(b, "<f8", n, o); o += 8 * n
            le = np.frombuffer(b, "<i4", n, o); o += 4 * n
            ri = np.frombuffer(b, "<i4", n, o); o += 4 * n
            va = np.frombuffer(b, "<f8", n * self.nc, o).reshape(n, self.nc); o += 8 * n * self.nc
            self.trees.append((fe, th, le, ri, va))
    def proba(self, X):
        X = np.asarray(X, dtype=np.float32).astype(np.float64); P = np.zeros((len(X), self.nc))
        for fe, th, le, ri, va in self.trees:
            node = np.zeros(len(X), dtype=np.int64); act = fe[node] >= 0
            while act.any():
                i = np.where(act)[0]; nd = node[i]
                go = X[i, fe[nd]] <= th[nd]
                node[i] = np.where(go, le[nd], ri[nd]); act = fe[node] >= 0
            P += va[node]
        return P / self.nt
