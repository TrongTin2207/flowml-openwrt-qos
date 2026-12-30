from data5 import *; from swapdiag import load, prob
L = load5(); X, y, T, tot = L["X"].copy(), L["y"], L["T"], L["tot"]; X[:, [2, 3, 4, 5, 152, 157, 158, 159]] = 0; M = load("off5g.fcm"); rng = np.random.default_rng(0)
names = ["tuổi flow"] * 2 + ["-"] * 4 + ["tổng gói/byte"] * 4 + ["cỡ gói TB, tỷ lệ chiều lên, tốc độ TB"] * 5
for w in ("cả đời", "5 nhịp cuối", "15 nhịp cuối"): names += [f"byte/gói mỗi nhịp ~1s ({w})"] * 39
names += ["cụm tải và khoảng nghỉ"] * 12 + ["yêu cầu chiều lên (request)"] * 6 + ["các flow khác cùng máy"] * 10 + ["cỡ gói + ACK từng nhịp, chu kỳ, đầu so với cuối"] * 27 + ["32 gói đầu: request/response"] * 17 + ["32 gói đầu: cỡ, giãn cách"] * 16; names = np.array(names)
def run(lo, hi):
    k = np.flatnonzero((L["now"] >= 3000) & (tot >= 2e6) & (T >= lo) & (T < hi) & np.isin(y, (0, 3))); k = np.concatenate([rng.choice(k[y[k] == c], min(1500, (y[k] == c).sum()), replace=False) for c in (0, 3)]); A, b = X[k], y[k]
    f = lambda Z: (np.log(prob(M, Z) + 1e-9) + M[0][1]).argmax(1); base = np.mean(f(A) == b); print(f"\n== tuổi {lo}-{hi}s, flow >= 2 MB: {len(k)} dòng, đúng {base:.3f}"); out = []
    for nm in dict.fromkeys(names):
        if nm == "-": continue
        Z = A.copy(); c = np.flatnonzero(names == nm); Z[:, c] = A[rng.permutation(len(A))][:, c]; out.append((base - np.mean(f(Z) == b), nm))
    for d, nm in sorted(out, reverse=True): print(f"  {d:+.3f}  {nm}")
    return A, b
run(0, 3); A, b = run(8, 1e9)
F = {"số nhịp ~1s không có byte xuống (15 nhịp cuối, %)": 15 + 78 + 27 + 5, "số cụm tải/phút": 133, "khoảng nghỉ TB giữa các cụm (nhịp)": 139, "chuỗi nhịp bận dài nhất": 142, "độ dao động byte xuống mỗi nhịp (cv, cả đời)": 15 + 27 + 1, "tỷ lệ nhịp có request": 145, "byte xuống / byte request (log)": 147, "tốc độ TB (kB/s)": 14, "phần byte xuống nằm ở 3 nhịp đầu": 183, "tỷ lệ nhịp toàn gói đầy": 186, "chu kỳ lặp mạnh nhất (tự tương quan)": 181}
print("\ntrung vị [10%-90%]            download | video")
for nm, i in F.items():
    v = [A[b == c][:, i] for c in (0, 3)]; v = [np.expm1(q) / 1e3 if i == 14 else q * 100 if "%" in nm else q for q in v]; print(f"  {nm}: " + " | ".join(f"{np.median(q):.2f} [{np.quantile(q, .1):.2f}-{np.quantile(q, .9):.2f}]" for q in v))
