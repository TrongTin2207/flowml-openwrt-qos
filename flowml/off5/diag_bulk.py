from data5 import *
L = load5(); X, y, T = L["X"], L["y"], L["T"]; rate = np.expm1(X[:, 14]); BD = L["now"]
n = X.shape[1]; print("cols", n)
# busy fraction of syncs: st() of downlink bytes over the last 15 syncs: zero share is item 5 of 9; layout: 15 + w*(36+3) + c*9
z = lambda w: X[:, 15 + w * 39 + 3 * 9 + 5]; cv = lambda w: X[:, 15 + w * 39 + 3 * 9 + 1]
for lo, hi in ((5, 15), (15, 40), (40, 100), (100, 700)):
    for r0, r1 in ((.5e6, 1.5e6), (1.5e6, 3e6), (3e6, 1e9)):
        k = (T >= lo) & (T < hi) & (rate >= r0) & (rate < r1) & (z(2) == 0)
        print(f"age {lo}-{hi}s rate {r0/1e6:.1f}-{r1/1e6:.1f} MB/s, never idle:", {f"{s}/{CL[c]}": (int((k & (y == c) & (L['src'] == s)).sum()), len(set(L["id"][k & (y == c) & (L['src'] == s)]))) for s in ("live", "fil") for c in (0, 3)}, flush=True)
k = (T >= 8) & (rate >= 1.5e6) & (z(2) == 0) & (y == 3); d = pd.DataFrame(dict(app=L["app"][k], base=L["base"][k], id=L["id"][k], MB=L["tot"][k] / 1e6, T=T[k], w=L["w"][k])); print(d.groupby(["app", "base"]).agg(flows=("id", "nunique"), rows=("id", "size"), MB=("MB", "max"), T=("T", "max"), w=("w", "sum")).sort_values("w", ascending=False).head(40).to_string())
k = (T >= 8) & (rate >= 1.5e6) & (z(2) == 0) & (y == 0); d = pd.DataFrame(dict(app=L["app"][k], id=L["id"][k], MB=L["tot"][k] / 1e6, T=T[k], w=L["w"][k])); print(d.groupby("app").agg(flows=("id", "nunique"), rows=("id", "size"), MB=("MB", "max"), T=("T", "max"), w=("w", "sum")).sort_values("w", ascending=False).head(25).to_string())
