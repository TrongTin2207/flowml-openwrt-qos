"""Mo phong phep tinh SO NGUYEN (nhu se viet trong eBPF) cho 20 dac trung cua model lab,
roi duyet cay bang so sanh so nguyen. So voi ban so thuc (F_ref.npy, trung rf_agent).

Quy uoc dau vao (giong rf_agent tren board):
  len[64]  : so nguyen byte (ip.len + 14, cat 1514, chieu xuong < 60 nang len 60)
  iat[1..63]: so nguyen micro giay (rint(dns/1000)); iat[0] bo
  dir[64]  : 1 = chieu len
Moi gia tri trung gian phai < 2^63 (kiem tra bang assert theo do dai bit)."""
import math, sys, numpy as np
sys.path.insert(0, '/home/claude/kml')
import rf_common as rc

QF = 16          # so bit phan le cho dac trung thuong
QR = 24          # cho ti le byte
QZ = 24          # cho z, skew, kurt
K = 25           # gia tri lon nhat dua vao momen < 2^K (m^2 * max^2 < 2^62)
I64 = (1 << 63) - 1

def tdiv(a, b):
    """Chia nguyen lam tron ve 0 (nhu C / eBPF voi so co dau)."""
    q = np.abs(a) // np.abs(b)
    return np.where((a < 0) != (b < 0), -q, q)

def isqrt_vec(a):
    return np.array([math.isqrt(int(v)) for v in a], dtype=np.int64)

def bitlen(a):
    return np.array([int(v).bit_length() for v in a], dtype=np.int64)

def chk(a, name):
    m = int(np.abs(a).max()) if a.size else 0
    assert m < (1 << 63), (name, m.bit_length())
    return m.bit_length()

MAXBITS = {}
def note(name, a):
    MAXBITS[name] = max(MAXBITS.get(name, 0), chk(a, name))

def stats8(x, pct_frac):
    """x: (N, m) int64 >= 0. Tra ve (N, 8) int64: min,max,mean,std,p25,p75 (Q16, don vi goc); skew,kurt (Q16)."""
    N, m = x.shape
    s = np.sort(x, axis=1)
    out = np.zeros((N, 8), np.int64)
    out[:, 0] = s[:, 0] << QF
    out[:, 1] = s[:, -1] << QF
    S = x.sum(1); note('S', S)
    out[:, 2] = (S << QF) // m; note('mean', S << QF)
    # phan vi kieu numpy: pos = (m-1)*q/100
    for col, q in ((4, 25), (5, 75)):
        pos_num = (m - 1) * q            # pos = pos_num/100
        lo = pos_num // 100; fr = pos_num % 100        # phan le = fr/100
        # (s_lo*(100-fr) + s_hi*fr)/100, phan le chi la 0, 25, 50, 75 -> chia het cho 4
        assert fr % 25 == 0
        a, b = (100 - fr) // 25, fr // 25          # trong so tren 4
        v = s[:, lo] * a + s[:, min(lo + 1, m - 1)] * b
        out[:, col] = v << (QF - 2)
    # thu nho neu qua lon (gia tri giu ti le cho std; skew/kurt khong doi theo ti le)
    mx = s[:, -1]
    k = np.maximum(bitlen(mx) - K, 0)
    xs = x >> k[:, None]
    S2 = xs.sum(1); Q2 = (xs * xs).sum(1); note('Q2', Q2)
    A = m * Q2 - S2 * S2; note('mQ2', m * Q2)        # A = m^2 * phuong sai (thang da thu nho)
    assert (A >= 0).all()
    # std = sqrt(A)/m * 2^k ; lay sqrt voi nhieu bit le nhat co the
    bA = bitlen(A)
    e = np.minimum(np.maximum((62 - bA) // 2, 0), 31)
    sq = isqrt_vec(A << (2 * e)); note('A<<2e', A << (2 * e))       # sqrt(A) * 2^e
    # std_Q16 = sq * 2^(QF - e + k) / m
    sh = QF - e + k
    stdv = np.where(sh >= 0, (sq << np.maximum(sh, 0)) // m, (sq >> np.maximum(-sh, 0)) // m)
    note('std', sq << np.maximum(sh, 0))
    out[:, 3] = stdv
    # skew, kurt qua z = d / sqrt(A), d = m*x - S (thang da thu nho)
    d = m * xs - S2[:, None]
    nz = A > 0
    sqs = np.where(nz, sq, 1)
    num = np.abs(d) << (QZ + e)[:, None]; note('d<<', num)
    z = num // sqs[:, None]
    z = np.where(d < 0, -z, z)                                         # Q16, |z| <= sqrt(m)
    z2 = (z * z) >> QZ; note('z*z', z * z)
    z3 = tdiv(z2 * z, np.int64(1 << QZ)); note('z2*z', z2 * z)
    z4 = (z2 * z2) >> QZ; note('z2*z2', z2 * z2)
    note('sum z4', z4.sum(1))
    sk = tdiv(z3.sum(1), np.int64(m))
    ku = z4.sum(1) // m - (3 << QZ)
    out[:, 6] = np.where(nz, sk, 0)
    out[:, 7] = np.where(nz, ku, 0)
    return out

def int_features(L, IUS, D):
    N = len(L)
    V = np.zeros((N, 20), np.int64)
    V[:, 0:8] = stats8(L, None)
    V[:, 8:16] = stats8(IUS[:, 1:], None)
    n = L.shape[1]
    up = D.sum(1); upb = (L * D).sum(1); tot = L.sum(1)
    V[:, 16] = (up << QF) // n
    V[:, 17] = np.where(tot > 0, (upb << QR) // np.maximum(tot, 1), 1 << (QR - 1)); note('upb<<', upb << QR)
    dur = IUS[:, 1:].sum(1)
    V[:, 18] = dur << QF
    V[:, 19] = np.where(dur > 0, ((n * 1000000) << QF) // np.maximum(dur, 1), 0)
    return V

# don vi va thang cua tung dac trung: gia tri so thuc (don vi model) * UNIT * 2^Q = V
UNIT = np.array([1] * 8 + [1e6] * 6 + [1, 1] + [1, 1, 1e6, 1], dtype=np.float64)
QBITS = np.array([QF] * 20); QBITS[17] = QR
QBITS[[6, 7, 14, 15]] = QZ

def f32le(V, scale, t):
    return float(np.float32(V / scale)) <= t

def thr_one(t, f):
    """So nguyen T lon nhat sao cho float32(T/scale) <= t (giong agent: dac trung ep float32 roi so voi nguong double)."""
    scale = UNIT[f] * 2.0 ** QBITS[f]
    v = math.floor(t * scale)
    ulp = abs(float(np.spacing(np.float32(t)))) * scale
    lo, hi = v - int(4 * ulp) - 4, v + int(4 * ulp) + 4
    assert f32le(lo, scale, t) and not f32le(hi, scale, t), (t, f)
    while hi - lo > 1:
        mid = (lo + hi) // 2
        if f32le(mid, scale, t): lo = mid
        else: hi = mid
    return lo

def int_thresholds(model, exact32=True):
    out = []
    for fe, th, le, ri, va in model.trees:
        t = np.zeros(len(fe), np.int64)
        for n in np.where(fe >= 0)[0]:
            f = int(fe[n])
            if exact32:
                t[n] = thr_one(float(th[n]), f)
            else:
                t[n] = math.floor(th[n] * UNIT[f] * 2.0 ** QBITS[f])
        out.append(t)
    return out

def leaves(model, X, thr=None):
    """Tra ve (N, ntrees) chi so la. X so thuc (so float32->float64 nhu agent) hoac so nguyen voi thr."""
    res = []
    for ti, (fe, th, le, ri, va) in enumerate(model.trees):
        node = np.zeros(len(X), np.int64); act = fe[node] >= 0
        while act.any():
            i = np.where(act)[0]; nd = node[i]
            if thr is None:
                go = X[i, fe[nd]] <= th[nd]
            else:
                go = X[i, fe[nd]] <= thr[ti][nd]
            node[i] = np.where(go, le[nd], ri[nd]); act = fe[node] >= 0
        res.append(node)
    return np.stack(res, 1)

if __name__ == '__main__':
    d = np.load('/home/claude/bw/off.npz', allow_pickle=True)
    L = d['L'].astype(np.int64)
    IUS = np.rint(d['I'] * 1e6).astype(np.int64)
    D = d['D'].astype(np.int64)
    meta = d['meta']
    F = np.load('/home/claude/kml/F_ref.npy')
    model = rc.RFB1(sys.argv[1])
    V = int_features(L, IUS, D)
    thr = int_thresholds(model)
    Xf = F.astype(np.float32).astype(np.float64)
    lf = leaves(model, Xf)
    li = leaves(model, V, thr)
    def proba(lv):
        P = np.zeros((len(lv), model.nc))
        for t, (fe, th, le, ri, va) in enumerate(model.trees):
            P += va[lv[:, t]]
        return P / model.nt
    Pf, Pi = proba(lf), proba(li)
    cf, ci = Pf.argmax(1), Pi.argmax(1)
    N = len(L)
    same_leaf = (lf == li).all(1)
    print(f'cua so: {N}')
    print(f'trung ca 10 la (xac suat giong het): {same_leaf.sum()} = {same_leaf.mean()*100:.4f}%')
    print(f'trung nhan lop: {(cf==ci).sum()} = {(cf==ci).mean()*100:.4f}%')
    print(f'trung nhan va p>=0.7 giong nhau: {((cf==ci)&((Pf.max(1)>=0.7)==(Pi.max(1)>=0.7))).mean()*100:.4f}%')
    print('so bit lon nhat cac gia tri trung gian:', MAXBITS)
    # dac trung nao gay lech: voi moi cay lech, tim nut dau tien re khac
    cnt = np.zeros(20, int)
    bad = np.where(~same_leaf)[0]
    for r in bad:
        for t, (fe, th, le, ri, va) in enumerate(model.trees):
            n = 0
            while fe[n] >= 0:
                gf = Xf[r, fe[n]] <= th[n]; gi = V[r, fe[n]] <= thr[t][n]
                if gf != gi:
                    cnt[fe[n]] += 1; break
                n = le[n] if gf else ri[n]
    print('so lan re khac theo dac trung:', {rc.FEATURES[i]: int(c) for i, c in enumerate(cnt) if c})
    np.save('/home/claude/kml/V_int.npy', V)
    np.save('/home/claude/kml/diff_rows.npy', bad)
